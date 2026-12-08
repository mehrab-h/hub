#pragma once

#include <stddef.h>
#include <stdint.h>

// AVRCP metadata cleanup runs once on the Classic node, close to the source.
// This keeps the S3 drawing path free of repeated UTF-8 sanitizing/copying.
namespace MetadataTextNormalizer {

inline bool isContinuation(uint8_t value) {
    return (value & 0xC0U) == 0x80U;
}

inline bool decodeUtf8(const uint8_t* input, size_t remaining,
                       uint32_t& codepoint, size_t& consumed) {
    if (input == nullptr || remaining == 0) return false;
    const uint8_t a = input[0];
    if (a < 0x80U) { codepoint = a; consumed = 1; return true; }
    if (a >= 0xC2U && a <= 0xDFU && remaining >= 2 && isContinuation(input[1])) {
        codepoint = (static_cast<uint32_t>(a & 0x1FU) << 6U) |
                    static_cast<uint32_t>(input[1] & 0x3FU);
        consumed = 2;
        return true;
    }
    if (a >= 0xE0U && a <= 0xEFU && remaining >= 3 &&
        isContinuation(input[1]) && isContinuation(input[2])) {
        const uint32_t cp = (static_cast<uint32_t>(a & 0x0FU) << 12U) |
                            (static_cast<uint32_t>(input[1] & 0x3FU) << 6U) |
                            static_cast<uint32_t>(input[2] & 0x3FU);
        if (cp >= 0x800U && !(cp >= 0xD800U && cp <= 0xDFFFU)) {
            codepoint = cp;
            consumed = 3;
            return true;
        }
    }
    if (a >= 0xF0U && a <= 0xF4U && remaining >= 4 &&
        isContinuation(input[1]) && isContinuation(input[2]) && isContinuation(input[3])) {
        const uint32_t cp = (static_cast<uint32_t>(a & 0x07U) << 18U) |
                            (static_cast<uint32_t>(input[1] & 0x3FU) << 12U) |
                            (static_cast<uint32_t>(input[2] & 0x3FU) << 6U) |
                            static_cast<uint32_t>(input[3] & 0x3FU);
        if (cp >= 0x10000U && cp <= 0x10FFFFU) {
            codepoint = cp;
            consumed = 4;
            return true;
        }
    }
    return false;
}

inline size_t encodedLength(uint32_t cp) {
    if (cp <= 0x7FU) return 1;
    if (cp <= 0x7FFU) return 2;
    if (cp <= 0xFFFFU) return 3;
    return 4;
}

inline bool appendCodepoint(char* output, size_t capacity, size_t& used, uint32_t cp) {
    const size_t needed = encodedLength(cp);
    if (capacity == 0 || used + needed >= capacity) return false;
    if (needed == 1) {
        output[used++] = static_cast<char>(cp);
    } else if (needed == 2) {
        output[used++] = static_cast<char>(0xC0U | (cp >> 6U));
        output[used++] = static_cast<char>(0x80U | (cp & 0x3FU));
    } else if (needed == 3) {
        output[used++] = static_cast<char>(0xE0U | (cp >> 12U));
        output[used++] = static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU));
        output[used++] = static_cast<char>(0x80U | (cp & 0x3FU));
    } else {
        output[used++] = static_cast<char>(0xF0U | (cp >> 18U));
        output[used++] = static_cast<char>(0x80U | ((cp >> 12U) & 0x3FU));
        output[used++] = static_cast<char>(0x80U | ((cp >> 6U) & 0x3FU));
        output[used++] = static_cast<char>(0x80U | (cp & 0x3FU));
    }
    return true;
}

inline bool isRemovedFormat(uint32_t cp) {
    if (cp == 0x061CU || cp == 0x00ADU || cp == 0x200BU ||
        cp == 0x200DU || cp == 0x200EU || cp == 0x200FU ||
        cp == 0x2060U || cp == 0xFEFFU) return true;
    if (cp >= 0x202AU && cp <= 0x202EU) return true;
    if (cp >= 0x2066U && cp <= 0x2069U) return true;
    return false;
}

// Returns the number of output bytes (excluding NUL). Always terminates output
// when capacity > 0 and never truncates in the middle of a UTF-8 codepoint.
// U+200C ZWNJ is preserved; Tatweel and invisible bidi/zero-width marks are removed.
inline size_t normalizeUtf8(const uint8_t* source, char* output, size_t capacity) {
    if (output == nullptr || capacity == 0) return 0;
    output[0] = '\0';
    if (source == nullptr) return 0;

    size_t inputLength = 0;
    while (source[inputLength] != 0) ++inputLength;

    size_t inputOffset = 0;
    size_t outputLength = 0;
    bool pendingSpace = false;
    while (inputOffset < inputLength) {
        uint32_t cp = 0;
        size_t consumed = 0;
        if (!decodeUtf8(source + inputOffset, inputLength - inputOffset, cp, consumed)) {
            // Skip one malformed byte; never copy an invalid UTF-8 fragment.
            ++inputOffset;
            continue;
        }
        inputOffset += consumed;

        if (cp == 0x0640U) continue; // Arabic Tatweel / Kashida
        if (isRemovedFormat(cp)) continue;
        if (cp == 0x00A0U || cp == 0x202FU || cp == 0x2028U || cp == 0x2029U ||
            cp <= 0x20U || (cp >= 0x7FU && cp <= 0x9FU)) {
            pendingSpace = outputLength > 0;
            continue;
        }
        if (cp == 0x064AU || cp == 0x0649U) cp = 0x06CCU; // Arabic Yeh -> Farsi Yeh
        else if (cp == 0x0643U) cp = 0x06A9U;             // Arabic Kaf -> Persian Kaf

        if (pendingSpace && outputLength > 0) {
            if (!appendCodepoint(output, capacity, outputLength, 0x20U)) break;
        }
        pendingSpace = false;
        if (!appendCodepoint(output, capacity, outputLength, cp)) break;
    }
    output[outputLength] = '\0';
    return outputLength;
}

} // namespace MetadataTextNormalizer
