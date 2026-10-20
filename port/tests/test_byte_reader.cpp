#include "assets/byte_reader.h"
#include "test.h"

TEST("ByteReader reads little-endian values") {
    const uint8_t d[] = {0x01, 0x34, 0x12, 0xFE, 0xFF, 0x78, 0x56, 0x34, 0x12};
    q::ByteReader r(d);
    CHECK_EQ(r.u8(), 0x01);
    CHECK_EQ(r.u16(), 0x1234);
    CHECK_EQ(r.s16(), -2);
    CHECK_EQ(r.u32(), 0x12345678u);
    CHECK(r.eof());
}

TEST("ByteReader throws on overrun") {
    const uint8_t d[] = {0x01};
    q::ByteReader r(d);
    CHECK_THROWS(r.u16());
    CHECK_THROWS(r.bytes(2));
    CHECK_THROWS(r.seek(2));
}
