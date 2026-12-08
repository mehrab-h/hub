#pragma once
#include <Arduino.h>
#include "interboard_protocol.h"
namespace MessageHandler {void begin();void update();bool processFrame(const InterboardProtocol::Frame&);void printStatus(Stream&);}
