use base64::Engine;
use serde_json::{json, Map, Value};
use serialport::SerialPort;
use std::io::{Read, Write};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};
use tauri::{AppHandle, Emitter, State};

struct SerialSession {
    writer: Arc<Mutex<Box<dyn SerialPort>>>,
    stop: Arc<AtomicBool>,
}

#[derive(Default)]
struct SerialManager {
    session: Mutex<Option<SerialSession>>,
}

fn emit_event(app: &AppHandle, payload: Value) {
    let _ = app.emit("serial-event", payload);
}

fn close_session(manager: &SerialManager) {
    if let Ok(mut current) = manager.session.lock() {
        if let Some(session) = current.take() {
            session.stop.store(true, Ordering::SeqCst);
        }
    }
}

fn parse_number(fields: &Map<String, Value>, key: &str, fallback: i64) -> i64 {
    fields.get(key)
        .and_then(|v| v.as_str().and_then(|s| s.parse::<i64>().ok()).or_else(|| v.as_i64()))
        .unwrap_or(fallback)
}

fn decode_hex(value: &str) -> String {
    let mut bytes = Vec::with_capacity(value.len() / 2);
    let chars: Vec<char> = value.chars().collect();
    for pair in chars.chunks(2) {
        if pair.len() != 2 { return String::new(); }
        let hex = format!("{}{}", pair[0], pair[1]);
        match u8::from_str_radix(&hex, 16) {
            Ok(byte) => bytes.push(byte),
            Err(_) => return String::new(),
        }
    }
    String::from_utf8_lossy(&bytes).into_owned()
}

fn parse_ahpc(line: &str) -> Option<(String, Value)> {
    let raw = line.trim();
    if !raw.starts_with("AHPC/1|") { return None; }
    let parts: Vec<&str> = raw.split('|').collect();
    let kind = parts.get(1)?.to_ascii_uppercase();
    match kind.as_str() {
        "HELLO" => Some((kind, json!({
            "firmware": parts.get(2).copied().unwrap_or("Unknown"),
            "protocol": parts.get(3).copied().unwrap_or("1")
        }))),
        "PONG" => Some((kind, json!({ "firmware": parts.get(2).copied().unwrap_or("Unknown") }))),
        "ACK" | "NACK" => Some((kind, json!({
            "operation": parts.get(2).copied().unwrap_or(""),
            "detail": parts.get(3).copied().unwrap_or("")
        }))),
        "STATE" => {
            let mut fields = Map::new();
            for item in parts.iter().skip(2) {
                if let Some((key, value)) = item.split_once('=') {
                    fields.insert(key.to_string(), Value::String(value.to_string()));
                }
            }
            let get = |key: &str, fallback: i64| parse_number(&fields, key, fallback);
            let state = json!({
                "uptime_ms": get("uptime", 0), "a2dp": get("a2dp", 0) != 0, "avrc": get("avrc", 0) != 0,
                "playback": get("play", 255), "volume": get("vol", -1), "position_ms": get("pos", 0),
                "duration_ms": get("dur", 0), "source": get("source", 0), "backlight": get("backlight", 200),
                "theme": get("theme", 1), "english_font": get("english_font", 0),
                "persian_font": get("persian_font", 0), "english_size": get("english_size", 0),
                "menu_size": get("menu_size", 0), "rgb_on": get("rgb_on", 0) != 0,
                "rgb_effect": get("rgb_effect", 0), "rgb_brightness": get("rgb_brightness", 35),
                "rgb_speed": get("rgb_speed", 5), "rgb_hue": get("rgb_hue", 198),
                "rgb_sensitivity": get("rgb_sensitivity", 5), "rgb_hw": get("rgb_hw", 0) != 0,
                "rgb_leds": get("rgb_leds", 0),
                "title": decode_hex(fields.get("title_hex").and_then(Value::as_str).unwrap_or("")),
                "artist": decode_hex(fields.get("artist_hex").and_then(Value::as_str).unwrap_or("")),
                "album": decode_hex(fields.get("album_hex").and_then(Value::as_str).unwrap_or("")),
                "extra": fields.clone(),
            });
            Some((kind, state))
        }
        _ => Some((kind, json!({ "raw": raw }))),
    }
}

// Cover lookup runs here, not in the web view: iTunes sends no CORS header, and fetching the picture
// in Rust also keeps working where the image host itself is unreachable from the web view.
const ART_HOSTS: &[&str] = &["itunes.apple.com", "mzstatic.com", "api.deezer.com", "dzcdn.net", "musicbrainz.org", "coverartarchive.org", "archive.org"];

fn art_agent(url: &str) -> Result<ureq::Request, String> {
    let host = url.strip_prefix("https://").and_then(|rest| rest.split('/').next()).ok_or("only https URLs are allowed")?;
    if !ART_HOSTS.iter().any(|allowed| host == *allowed || host.ends_with(&format!(".{allowed}"))) {
        return Err(format!("host not allowed: {host}"));
    }
    Ok(ureq::AgentBuilder::new()
        .user_agent("AudioHubDesktop/0.6 ( https://audiohub.local )")
        .timeout(Duration::from_secs(8))
        .build()
        .get(url))
}

#[tauri::command]
async fn http_text(url: String) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || {
        art_agent(&url)?.call().map_err(|error| error.to_string())?.into_string().map_err(|error| error.to_string())
    }).await.map_err(|error| error.to_string())?
}

/// Downloads a picture and returns it as a data: URL, so the web view never needs the image host.
#[tauri::command]
async fn http_image(url: String) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || {
        let response = art_agent(&url)?.call().map_err(|error| error.to_string())?;
        let kind = response.content_type().to_string();
        if !kind.starts_with("image/") { return Err(format!("not an image: {kind}")); }
        let mut bytes = Vec::new();
        response.into_reader().take(4_000_000).read_to_end(&mut bytes).map_err(|error| error.to_string())?;
        Ok(format!("data:{kind};base64,{}", base64::engine::general_purpose::STANDARD.encode(bytes)))
    }).await.map_err(|error| error.to_string())?
}

#[tauri::command]
fn serial_list_ports() -> Result<Vec<String>, String> {
    let ports = serialport::available_ports().map_err(|error| error.to_string())?;
    Ok(ports.into_iter().map(|port| port.port_name).collect())
}

#[tauri::command]
fn serial_open(app: AppHandle, manager: State<'_, SerialManager>, port_name: String) -> Result<(), String> {
    close_session(&manager);
    let mut port = serialport::new(&port_name, 115_200)
        .timeout(Duration::from_millis(100))
        .open()
        .map_err(|error| format!("Could not open {port_name}: {error}"))?;
    let reader = port.try_clone().map_err(|error| format!("Could not clone serial port: {error}"))?;
    let writer: Arc<Mutex<Box<dyn SerialPort>>> = Arc::new(Mutex::new(port));
    let thread_writer = Arc::clone(&writer);
    let stop = Arc::new(AtomicBool::new(false));
    let thread_stop = Arc::clone(&stop);

    {
        let mut current = manager.session.lock().map_err(|_| "Serial state is unavailable".to_string())?;
        *current = Some(SerialSession { writer: Arc::clone(&writer), stop: Arc::clone(&stop) });
    }

    let app_for_thread = app.clone();
    thread::Builder::new().name("audiohub-ahpc-reader".into()).spawn(move || {
        let started = Instant::now();
        let mut last_poll = Instant::now() - Duration::from_secs(2);
        let mut last_rx = Instant::now();
        let mut ping_sent = false;
        let mut handshake_seen = false;
        let mut buffer: Vec<u8> = Vec::with_capacity(512);
        let mut reader = reader;

        emit_event(&app_for_thread, json!({ "type": "log", "message": format!("Serial port {port_name} opened at 115200 baud") }));

        while !thread_stop.load(Ordering::SeqCst) {
            if last_poll.elapsed() >= Duration::from_millis(850) {
                match thread_writer.lock() {
                    Ok(mut output) => {
                        if let Err(error) = output.write_all(b"AHPC/1|GET\n") {
                            emit_event(&app_for_thread, json!({ "type": "error", "error": format!("Serial write failed: {error}") }));
                            break;
                        }
                        emit_event(&app_for_thread, json!({ "type": "traffic", "direction": "TX", "line": "AHPC/1|GET" }));
                        if !ping_sent {
                            if let Err(error) = output.write_all(b"AHPC/1|PING\n") {
                                emit_event(&app_for_thread, json!({ "type": "error", "error": format!("Initial handshake PING failed: {error}") }));
                                break;
                            }
                            emit_event(&app_for_thread, json!({ "type": "traffic", "direction": "TX", "line": "AHPC/1|PING" }));
                            ping_sent = true;
                        }
                    }
                    Err(_) => {
                        emit_event(&app_for_thread, json!({ "type": "error", "error": "Serial writer lock poisoned" }));
                        break;
                    }
                }
                last_poll = Instant::now();
            }

            if !handshake_seen && started.elapsed() > Duration::from_secs(6) {
                emit_event(&app_for_thread, json!({ "type": "error", "error": "Port opened, but no AHPC/1 reply was received within 6 seconds. Check the S3 firmware and USB cable." }));
                break;
            }
            if handshake_seen && last_rx.elapsed() > Duration::from_secs(6) {
                emit_event(&app_for_thread, json!({ "type": "error", "error": "Device stopped responding for more than 6 seconds." }));
                break;
            }

            let mut chunk = [0u8; 256];
            match reader.read(&mut chunk) {
                Ok(0) => thread::sleep(Duration::from_millis(20)),
                Ok(count) => {
                    for byte in &chunk[..count] {
                        if *byte == b'\n' {
                            let line = String::from_utf8_lossy(&buffer).trim().to_string();
                            buffer.clear();
                            if line.is_empty() { continue; }
                            if let Some((kind, data)) = parse_ahpc(&line) {
                                last_rx = Instant::now();
                                emit_event(&app_for_thread, json!({ "type": "traffic", "direction": "RX", "line": if line.len() > 220 { format!("{}…", line.chars().take(217).collect::<String>()) } else { line.clone() } }));
                                if matches!(kind.as_str(), "HELLO" | "STATE" | "PONG") && !handshake_seen {
                                    handshake_seen = true;
                                    let firmware = data.get("firmware").and_then(Value::as_str).unwrap_or("Audio Hub");
                                    emit_event(&app_for_thread, json!({ "type": "connection", "connected": true, "detail": format!("Audio Hub · {firmware}") }));
                                }
                                emit_event(&app_for_thread, json!({ "type": "protocol", "kind": kind, "data": data }));
                                if kind == "STATE" {
                                    emit_event(&app_for_thread, json!({ "type": "state", "state": data }));
                                }
                            } else {
                                emit_event(&app_for_thread, json!({ "type": "log", "message": line }));
                            }
                        } else if buffer.len() < 8192 {
                            buffer.push(*byte);
                        } else {
                            buffer.clear();
                            emit_event(&app_for_thread, json!({ "type": "error", "error": "AHPC line exceeded 8192 bytes and was discarded." }));
                        }
                    }
                }
                Err(error) if matches!(error.kind(), std::io::ErrorKind::TimedOut | std::io::ErrorKind::WouldBlock) => {}
                Err(error) => {
                    emit_event(&app_for_thread, json!({ "type": "error", "error": format!("Serial read failed: {error}") }));
                    break;
                }
            }
        }
        if !thread_stop.load(Ordering::SeqCst) {
            emit_event(&app_for_thread, json!({ "type": "connection", "connected": false, "detail": "Serial session ended" }));
        }
    }).map_err(|error| format!("Could not start serial reader: {error}"))?;

    Ok(())
}

#[tauri::command]
fn serial_write(manager: State<'_, SerialManager>, line: String) -> Result<(), String> {
    if !line.starts_with("AHPC/1|") || !line.ends_with('\n') || line.contains('\r') {
        return Err("Rejected invalid AHPC frame".into());
    }
    let current = manager.session.lock().map_err(|_| "Serial state is unavailable".to_string())?;
    let Some(session) = current.as_ref() else { return Err("No serial session is open".into()); };
    let mut port = session.writer.lock().map_err(|_| "Serial writer is unavailable".to_string())?;
    port.write_all(line.as_bytes()).map_err(|error| format!("Serial write failed: {error}"))?;
    Ok(())
}

#[tauri::command]
fn serial_close(app: AppHandle, manager: State<'_, SerialManager>) -> Result<(), String> {
    close_session(&manager);
    emit_event(&app, json!({ "type": "connection", "connected": false, "detail": "Disconnected" }));
    Ok(())
}

pub fn run() {
    tauri::Builder::default()
        .manage(SerialManager::default())
        .invoke_handler(tauri::generate_handler![http_text, http_image, serial_list_ports, serial_open, serial_write, serial_close])
        .run(tauri::generate_context!())
        .expect("error while running Audio Hub Desktop");
}
