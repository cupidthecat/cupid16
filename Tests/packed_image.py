"""Make small backward packed streams for the executable loader tests."""

import struct


class Stream:
    def __init__(self, last_byte):
        self.events = []
        # Only the third length range uses more than one possible value.
        for index in range(52):
            width = 9 if index == 2 else 0
            self.bits(width & 7, 3)
            self.bits(width >> 3, 1)
        self.byte(last_byte)

    def bits(self, value, width):
        self.events.extend((True, (value >> index) & 1) for index in reversed(range(width)))

    def byte(self, value):
        self.events.append((False, value))

    def control(self, index):
        self.bits(0, index + 1)
        self.bits(1, 1)

    def literals(self, data):
        self.control(17)
        self.byte(len(data) >> 8)
        self.byte(len(data) & 255)
        for value in reversed(data):
            self.byte(value)

    def finish(self):
        self.control(16)
        bits = [value for is_bit, value in self.events if is_bit]
        initial = len(bits) % 8
        result = [sum(value << (7 - index) for index, value in enumerate(bits[:initial])) |
                  (1 << (7 - initial))]
        cursor = 0
        next_group = initial
        for is_bit, value in self.events:
            if is_bit:
                if cursor == next_group:
                    result.append(sum(bit << (7 - index)
                                      for index, bit in enumerate(bits[cursor:cursor + 8])))
                    next_group += 8
                cursor += 1
            else:
                result.append(value)
        return bytes(reversed(result))


def fixtures(application):
    code_length, data_length = struct.unpack_from("<II", application, 8)
    code = application[32:32 + code_length]
    data = application[32 + code_length:]
    assert len(data) == data_length and data[:4] == bytes(4)

    tail = bytes(index % 251 for index in range(700))
    text = Stream(tail[-1])
    text.literals(b"\x90" + tail[:-1])
    text.control(2)
    text.bits(1, 1)  # Length 300 is 297 above the base of range 2.
    text.byte(41)
    text.bits(0, 4)  # Copy the next byte back over the run of NOPs.
    text.literals(code)
    stored_code = text.finish()

    contents = Stream(data[-1])
    contents.literals(data[3:-1])
    contents.control(0)
    contents.bits(0, 2)  # One-byte copy at distance one.
    contents.bits(1, 1)
    contents.byte(0)     # A literal separates the two matches.
    contents.control(0)
    contents.bits(1, 1)  # Reuse the preceding match distance.
    stored_data = contents.finish()

    bad_match = Stream(0)
    bad_match.control(0)
    bad_match.bits(1, 2)  # Distance two with only one byte written.

    def image(text, initialized, expanded, packed_text=0, packed_data=0):
        header = bytearray(application[:32] + bytes(32))
        header[4] = 64
        struct.pack_into("<I", header, 8, expanded)
        struct.pack_into("<HH", header, 56, packed_text, packed_data)
        return bytes(header) + text + initialized

    expanded_code = code_length + 301 + len(tail)
    packed = image(stored_code, stored_data, expanded_code, len(stored_code), len(stored_data))
    too_far = bad_match.finish()
    relocation = bytearray(packed)
    relocation[32] = 8
    far_text = bytearray(packed)
    far_text[48] = 1
    return {
        "packed": packed,
        "packed-text": image(stored_code, data, expanded_code, packed_text=len(stored_code)),
        "packed-data": image(code, stored_data, code_length, packed_data=len(stored_data)),
        "extended": image(code, data, code_length),
        "short-header": packed[:63],
        "short-stream": packed[:-1],
        "wrong-size": image(stored_code, data, expanded_code + 1, len(stored_code)),
        "extra-byte": image(b"\0" + stored_code, data, expanded_code, len(stored_code) + 1),
        "bad-match": image(too_far, data, code_length, len(too_far)),
        "relocation": bytes(relocation),
        "far-text": bytes(far_text),
    }
