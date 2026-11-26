#include "utils/JavaSerialization.h"

#include <algorithm>
#include <cstring>

namespace odv::javaser {

namespace {

constexpr uint16_t STREAM_MAGIC = 0xACED;
constexpr uint16_t STREAM_VERSION = 5;
constexpr uint8_t TC_NULL = 0x70;
constexpr uint8_t TC_REFERENCE = 0x71;
constexpr uint8_t TC_CLASSDESC = 0x72;
constexpr uint8_t TC_OBJECT = 0x73;
constexpr uint8_t TC_STRING = 0x74;
constexpr uint8_t TC_ARRAY = 0x75;
constexpr uint8_t TC_CLASS = 0x76;
constexpr uint8_t TC_BLOCKDATA = 0x77;
constexpr uint8_t TC_ENDBLOCKDATA = 0x78;
constexpr uint8_t TC_RESET = 0x79;
constexpr uint8_t TC_BLOCKDATALONG = 0x7A;
constexpr uint8_t TC_EXCEPTION = 0x7B;
constexpr uint8_t TC_LONGSTRING = 0x7C;
constexpr uint8_t TC_PROXYCLASSDESC = 0x7D;
constexpr uint8_t TC_ENUM = 0x7E;
constexpr uint32_t BASE_WIRE_HANDLE = 0x7E0000;

constexpr uint8_t SC_WRITE_METHOD = 0x01;
constexpr uint8_t SC_SERIALIZABLE = 0x02;
constexpr uint8_t SC_EXTERNALIZABLE = 0x04;
constexpr uint8_t SC_BLOCK_DATA = 0x08;

constexpr size_t MAX_BLOCK_SIZE = 1024;  // ObjectOutputStream.BlockDataOutputStream

[[noreturn]] void fail(const std::string& what) { throw SerializationError(what); }

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

void appendUnit3(std::string& out, uint32_t u) {
    out += static_cast<char>(0xE0 | (u >> 12));
    out += static_cast<char>(0x80 | ((u >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (u & 0x3F));
}

} // namespace

std::string toModifiedUtf8(const std::string& utf8) {
    std::string out;
    const auto* s = reinterpret_cast<const unsigned char*>(utf8.data());
    const size_t n = utf8.size();
    size_t i = 0;
    while (i < n) {
        uint32_t cp;
        const unsigned char b = s[i];
        size_t len = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 0;
        bool ok = len != 0 && i + len <= n;
        for (size_t k = 1; ok && k < len; ++k) ok = (s[i + k] & 0xC0) == 0x80;
        if (!ok) {
            cp = 0xFFFD;
            len = 1;
        } else if (len == 1) {
            cp = b;
        } else if (len == 2) {
            cp = ((b & 0x1F) << 6) | (s[i + 1] & 0x3F);
        } else if (len == 3) {
            cp = ((b & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
        } else {
            cp = ((b & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
        }
        i += len;

        if (cp == 0) {
            out += static_cast<char>(0xC0);
            out += static_cast<char>(0x80);
        } else if (cp < 0x10000) {
            appendUtf8(out, cp);
        } else {
            cp -= 0x10000;
            appendUnit3(out, 0xD800 + (cp >> 10));
            appendUnit3(out, 0xDC00 + (cp & 0x3FF));
        }
    }
    return out;
}

std::string fromModifiedUtf8(const std::string& m) {
    std::vector<uint16_t> units;
    const auto* s = reinterpret_cast<const unsigned char*>(m.data());
    const size_t n = m.size();
    for (size_t i = 0; i < n;) {
        const unsigned char b = s[i];
        if (b < 0x80) {
            units.push_back(b);
            i += 1;
        } else if ((b >> 5) == 6) {
            if (i + 2 > n || (s[i + 1] & 0xC0) != 0x80) fail("malformed modified UTF-8");
            units.push_back(static_cast<uint16_t>(((b & 0x1F) << 6) | (s[i + 1] & 0x3F)));
            i += 2;
        } else if ((b >> 4) == 14) {
            if (i + 3 > n || (s[i + 1] & 0xC0) != 0x80 || (s[i + 2] & 0xC0) != 0x80) fail("malformed modified UTF-8");
            units.push_back(static_cast<uint16_t>(((b & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F)));
            i += 3;
        } else {
            fail("malformed modified UTF-8");
        }
    }

    std::string out;
    for (size_t i = 0; i < units.size(); ++i) {
        const uint32_t u = units[i];
        if (u >= 0xD800 && u < 0xDC00 && i + 1 < units.size() && units[i + 1] >= 0xDC00 && units[i + 1] < 0xE000) {
            appendUtf8(out, 0x10000 + ((u - 0xD800) << 10) + (units[i + 1] - 0xDC00));
            ++i;
        } else if (u >= 0xD800 && u < 0xE000) {
            appendUtf8(out, 0xFFFD);  // lone surrogate
        } else {
            appendUtf8(out, u);
        }
    }
    return out;
}

const Value* Object::field(const std::string& name) const {
    // Subclass fields come last; prefer them when names are shadowed.
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
        if (it->first == name) return &it->second;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Reader
// ---------------------------------------------------------------------------

Reader::Reader(std::vector<uint8_t> data) : data_(std::move(data)) {
    if (raw16() != STREAM_MAGIC) fail("not a Java serialization stream");
    if (raw16() != STREAM_VERSION) fail("unsupported serialization stream version");
}

uint8_t Reader::raw8() {
    if (pos_ >= data_.size()) fail("unexpected end of stream");
    return data_[pos_++];
}

uint8_t Reader::peekRaw() const {
    if (pos_ >= data_.size()) fail("unexpected end of stream");
    return data_[pos_];
}

uint16_t Reader::raw16() {
    const uint16_t hi = raw8();
    return static_cast<uint16_t>((hi << 8) | raw8());
}

uint32_t Reader::raw32() {
    const uint32_t hi = raw16();
    return (hi << 16) | raw16();
}

uint64_t Reader::raw64() {
    const uint64_t hi = raw32();
    return (hi << 32) | raw32();
}

std::string Reader::rawUtf() {
    const size_t len = raw16();
    if (pos_ + len > data_.size()) fail("unexpected end of stream");
    std::string s(reinterpret_cast<const char*>(data_.data() + pos_), len);
    pos_ += len;
    return fromModifiedUtf8(s);
}

uint8_t Reader::data8() {
    while (blockRemaining_ == 0) {
        const uint8_t tc = raw8();
        if (tc == TC_BLOCKDATA) {
            blockRemaining_ = raw8();
        } else if (tc == TC_BLOCKDATALONG) {
            const uint32_t len = raw32();
            if (len > 0x7FFFFFFF) fail("negative block data length");
            blockRemaining_ = len;
        } else if (tc == TC_RESET) {
            handles_.clear();
        } else {
            fail("expected primitive data, found an object (or end of data)");
        }
    }
    --blockRemaining_;
    return raw8();
}

int8_t Reader::readByte() { return static_cast<int8_t>(data8()); }
bool Reader::readBoolean() { return data8() != 0; }

int16_t Reader::readShort() {
    const uint16_t hi = data8();
    return static_cast<int16_t>((hi << 8) | data8());
}

int32_t Reader::readInt() {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v = (v << 8) | data8();
    return static_cast<int32_t>(v);
}

int64_t Reader::readLong() {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | data8();
    return static_cast<int64_t>(v);
}

float Reader::readFloat() {
    const uint32_t bits = static_cast<uint32_t>(readInt());
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

double Reader::readDouble() {
    const uint64_t bits = static_cast<uint64_t>(readLong());
    double d;
    std::memcpy(&d, &bits, sizeof d);
    return d;
}

void Reader::readFully(uint8_t* dst, size_t n) {
    for (size_t i = 0; i < n; ++i) dst[i] = data8();
}

ObjectPtr Reader::readObject() {
    if (blockRemaining_ > 0) fail("readObject() with unread primitive data (OptionalDataException)");
    while (peekRaw() == TC_RESET) {
        raw8();
        handles_.clear();
    }
    const uint8_t tc = peekRaw();
    if (tc == TC_BLOCKDATA || tc == TC_BLOCKDATALONG) fail("readObject() found primitive data (OptionalDataException)");
    return readContent();
}

std::string Reader::readString() {
    ObjectPtr o = readObject();
    if (!o) return "";
    if (o->kind != Object::Kind::String) fail("expected a String");
    return o->str;
}

ObjectPtr Reader::handleAt(uint32_t handle) const {
    if (handle < BASE_WIRE_HANDLE || handle - BASE_WIRE_HANDLE >= handles_.size()) fail("invalid back-reference");
    return handles_[handle - BASE_WIRE_HANDLE];
}

ObjectPtr Reader::readContent() {
    const uint8_t tc = raw8();
    switch (tc) {
        case TC_NULL: return nullptr;
        case TC_REFERENCE: return handleAt(raw32());
        case TC_CLASSDESC:
        case TC_PROXYCLASSDESC: {
            auto desc = readClassDescBody(tc);
            for (auto it = handles_.rbegin(); it != handles_.rend(); ++it)
                if (*it && (*it)->kind == Object::Kind::ClassDesc && (*it)->desc == desc) return *it;
            fail("class descriptor handle lost");
        }
        case TC_STRING:
        case TC_LONGSTRING: {
            const uint64_t len = tc == TC_STRING ? raw16() : raw64();
            if (len > data_.size() - pos_) fail("unexpected end of stream");
            auto o = std::make_shared<Object>();
            o->kind = Object::Kind::String;
            o->str = fromModifiedUtf8(std::string(reinterpret_cast<const char*>(data_.data() + pos_), len));
            pos_ += static_cast<size_t>(len);
            assign(o);
            return o;
        }
        case TC_OBJECT: {
            auto desc = readClassDesc();
            if (!desc) fail("object without class descriptor");
            auto o = std::make_shared<Object>();
            o->kind = Object::Kind::Instance;
            o->desc = desc;
            assign(o);
            readClassData(*o, desc);
            return o;
        }
        case TC_ARRAY: {
            auto desc = readClassDesc();
            if (!desc || desc->name.size() < 2 || desc->name[0] != '[') fail("array without array class");
            auto o = std::make_shared<Object>();
            o->kind = Object::Kind::Array;
            o->desc = desc;
            assign(o);
            const int32_t size = static_cast<int32_t>(raw32());
            if (size < 0 || static_cast<size_t>(size) > data_.size() - pos_) fail("invalid array length");
            const char component = desc->name[1];
            o->elements.reserve(size);
            for (int32_t i = 0; i < size; ++i) o->elements.push_back(readFieldValue(component));
            return o;
        }
        case TC_CLASS: {
            auto o = std::make_shared<Object>();
            o->kind = Object::Kind::Class;
            o->desc = readClassDesc();
            assign(o);
            return o;
        }
        case TC_ENUM: {
            auto desc = readClassDesc();
            auto o = std::make_shared<Object>();
            o->kind = Object::Kind::Enum;
            o->desc = desc;
            assign(o);
            ObjectPtr name = readContent();
            if (!name || name->kind != Object::Kind::String) fail("enum constant without a name");
            o->str = name->str;
            return o;
        }
        case TC_RESET:
            handles_.clear();
            return readContent();
        case TC_EXCEPTION: fail("stream contains a serialized exception");
        default: fail("unknown type code in stream");
    }
}

std::shared_ptr<ClassDesc> Reader::readClassDesc() {
    const uint8_t tc = raw8();
    switch (tc) {
        case TC_NULL: return nullptr;
        case TC_REFERENCE: {
            ObjectPtr o = handleAt(raw32());
            if (!o || o->kind != Object::Kind::ClassDesc) fail("reference is not a class descriptor");
            return o->desc;
        }
        case TC_CLASSDESC:
        case TC_PROXYCLASSDESC: return readClassDescBody(tc);
        default: fail("expected a class descriptor");
    }
}

std::shared_ptr<ClassDesc> Reader::readClassDescBody(uint8_t tc) {
    auto desc = std::make_shared<ClassDesc>();
    auto holder = std::make_shared<Object>();
    holder->kind = Object::Kind::ClassDesc;
    holder->desc = desc;
    assign(holder);

    if (tc == TC_PROXYCLASSDESC) {
        const int32_t count = static_cast<int32_t>(raw32());
        if (count < 0 || count > 65535) fail("invalid proxy interface count");
        for (int32_t i = 0; i < count; ++i) desc->proxyInterfaces.push_back(rawUtf());
        desc->flags = SC_SERIALIZABLE;
    } else {
        desc->name = rawUtf();
        desc->serialVersionUID = static_cast<int64_t>(raw64());
        desc->flags = raw8();
        const int16_t fieldCount = static_cast<int16_t>(raw16());
        if (fieldCount < 0) fail("negative field count");
        for (int i = 0; i < fieldCount; ++i) {
            FieldDesc f;
            f.type = static_cast<char>(raw8());
            f.name = rawUtf();
            if (f.type == 'L' || f.type == '[') {
                ObjectPtr cls = readContent();
                if (!cls || cls->kind != Object::Kind::String) fail("field type is not a String");
                f.className = cls->str;
            } else if (std::strchr("BCDFIJSZ", f.type) == nullptr || f.type == 0) {
                fail("invalid field type code");
            }
            desc->fields.push_back(std::move(f));
        }
    }

    skipAnnotation();
    desc->super = readClassDesc();
    return desc;
}

void Reader::skipAnnotation() {
    for (;;) {
        const uint8_t tc = peekRaw();
        if (tc == TC_ENDBLOCKDATA) {
            raw8();
            return;
        }
        if (tc == TC_BLOCKDATA || tc == TC_BLOCKDATALONG) {
            raw8();
            const size_t len = tc == TC_BLOCKDATA ? raw8() : raw32();
            if (len > data_.size() - pos_) fail("unexpected end of stream");
            pos_ += len;
        } else {
            readContent();
        }
    }
}

Value Reader::readFieldValue(char type) {
    Value v;
    v.type = type;
    switch (type) {
        case 'B': v.i = static_cast<int8_t>(raw8()); break;
        case 'Z': v.i = raw8() != 0; break;
        case 'C': v.i = raw16(); break;
        case 'S': v.i = static_cast<int16_t>(raw16()); break;
        case 'I': v.i = static_cast<int32_t>(raw32()); break;
        case 'J': v.i = static_cast<int64_t>(raw64()); break;
        case 'F': {
            const uint32_t bits = raw32();
            float f;
            std::memcpy(&f, &bits, sizeof f);
            v.d = f;
            break;
        }
        case 'D': {
            const uint64_t bits = raw64();
            std::memcpy(&v.d, &bits, sizeof v.d);
            break;
        }
        case 'L':
        case '[': v.obj = readContent(); break;
        default: fail("invalid value type code");
    }
    return v;
}

void Reader::readClassData(Object& obj, const std::shared_ptr<ClassDesc>& desc) {
    std::vector<std::shared_ptr<ClassDesc>> chain;
    for (auto d = desc; d; d = d->super) {
        chain.push_back(d);
        if (chain.size() > 256) fail("class hierarchy too deep");
    }
    std::reverse(chain.begin(), chain.end());

    for (const auto& d : chain) {
        if (d->flags & SC_EXTERNALIZABLE) {
            if (!(d->flags & SC_BLOCK_DATA)) fail("externalizable data in the old protocol is not supported");
            skipAnnotation();
        } else if (d->flags & SC_SERIALIZABLE) {
            // Assumes a custom writeObject called defaultWriteObject first, as
            // the serialization specification recommends.
            for (const auto& f : d->fields) obj.fields.emplace_back(f.name, readFieldValue(f.type));
            if (d->flags & SC_WRITE_METHOD) skipAnnotation();
        }
    }
}

// ---------------------------------------------------------------------------
// Writer
// ---------------------------------------------------------------------------

Writer::Writer() {
    raw16(STREAM_MAGIC);
    raw16(STREAM_VERSION);
}

void Writer::raw16(uint16_t v) {
    raw8(static_cast<uint8_t>(v >> 8));
    raw8(static_cast<uint8_t>(v));
}

void Writer::raw32(uint32_t v) {
    raw16(static_cast<uint16_t>(v >> 16));
    raw16(static_cast<uint16_t>(v));
}

void Writer::raw64(uint64_t v) {
    raw32(static_cast<uint32_t>(v >> 32));
    raw32(static_cast<uint32_t>(v));
}

void Writer::rawUtf(const std::string& m) {
    if (m.size() > 0xFFFF) fail("UTF string too long");
    raw16(static_cast<uint16_t>(m.size()));
    out_.insert(out_.end(), m.begin(), m.end());
}

void Writer::flushBlock() {
    if (block_.empty()) return;
    if (block_.size() <= 0xFF) {
        raw8(TC_BLOCKDATA);
        raw8(static_cast<uint8_t>(block_.size()));
    } else {
        raw8(TC_BLOCKDATALONG);
        raw32(static_cast<uint32_t>(block_.size()));
    }
    out_.insert(out_.end(), block_.begin(), block_.end());
    block_.clear();
}

void Writer::write(const uint8_t* data, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        block_.push_back(data[i]);
        if (block_.size() >= MAX_BLOCK_SIZE) flushBlock();
    }
}

void Writer::writeByte(int8_t v) {
    const uint8_t b = static_cast<uint8_t>(v);
    write(&b, 1);
}

void Writer::writeShort(int16_t v) {
    const uint8_t b[2] = {static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8), static_cast<uint8_t>(v)};
    write(b, 2);
}

void Writer::writeInt(int32_t v) {
    const uint32_t u = static_cast<uint32_t>(v);
    const uint8_t b[4] = {static_cast<uint8_t>(u >> 24), static_cast<uint8_t>(u >> 16), static_cast<uint8_t>(u >> 8),
                          static_cast<uint8_t>(u)};
    write(b, 4);
}

void Writer::writeLong(int64_t v) {
    writeInt(static_cast<int32_t>(static_cast<uint64_t>(v) >> 32));
    writeInt(static_cast<int32_t>(static_cast<uint64_t>(v)));
}

void Writer::writeFloat(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    writeInt(static_cast<int32_t>(bits));
}

void Writer::writeString(const std::string& utf8) {
    flushBlock();
    const std::string m = toModifiedUtf8(utf8);
    if (m.size() <= 0xFFFF) {
        raw8(TC_STRING);
        raw16(static_cast<uint16_t>(m.size()));
    } else {
        raw8(TC_LONGSTRING);
        raw64(m.size());
    }
    out_.insert(out_.end(), m.begin(), m.end());
}

void Writer::writeIntObject(const std::string& className, int64_t serialVersionUID, const std::vector<IntField>& fields) {
    flushBlock();
    // ObjectStreamClass orders fields primitives first, then by name.
    std::vector<IntField> sorted = fields;
    std::sort(sorted.begin(), sorted.end(), [](const IntField& a, const IntField& b) { return a.name < b.name; });

    raw8(TC_OBJECT);
    raw8(TC_CLASSDESC);
    rawUtf(toModifiedUtf8(className));
    raw64(static_cast<uint64_t>(serialVersionUID));
    raw8(SC_SERIALIZABLE);
    raw16(static_cast<uint16_t>(sorted.size()));
    for (const auto& f : sorted) {
        raw8('I');
        rawUtf(toModifiedUtf8(f.name));
    }
    raw8(TC_ENDBLOCKDATA);  // no class annotation
    raw8(TC_NULL);          // no serializable superclass
    for (const auto& f : sorted) raw32(static_cast<uint32_t>(f.value));
}

std::vector<uint8_t> Writer::finish() {
    flushBlock();
    return std::move(out_);
}

} // namespace odv::javaser
