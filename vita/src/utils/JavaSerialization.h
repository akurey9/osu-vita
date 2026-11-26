#pragma once
// Java Object Serialization Stream Protocol (java.io.ObjectInputStream /
// ObjectOutputStream), enough for .odr replays.
//
// Reader: a general parser of the protocol (strings, class descriptors,
// objects with default field data, arrays, enums, classes, back-references,
// resets, custom writeObject data and block-data primitives). It does not
// instantiate Java classes; objects come back as a generic tree. That is what
// legacy (version < 7) replays need: their mods are an EnumSet<GameMod>,
// serialised through java.util.EnumSet$SerializationProxy.
//
// Writer: block-data primitives (split into blocks of up to 1024 bytes, as
// ObjectOutputStream does), strings, and simple objects whose class has only
// primitive fields (Replay$ReplayVersion). Every string is written as a new
// object; Java writes a back-reference only for the same String instance,
// which readers treat identically.

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace odv::javaser {

struct SerializationError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct ClassDesc;
struct Object;
using ObjectPtr = std::shared_ptr<Object>;

struct FieldDesc {
    char type;              // B C D F I J S Z L [
    std::string name;
    std::string className;  // for L and [ (JVM signature, e.g. "Ljava/lang/Class;")
};

struct ClassDesc {
    std::string name;
    int64_t serialVersionUID = 0;
    uint8_t flags = 0;
    std::vector<FieldDesc> fields;
    std::vector<std::string> proxyInterfaces;  // proxy class descriptors only
    std::shared_ptr<ClassDesc> super;
};

// A field or array element: a primitive (stored widened) or an object reference.
struct Value {
    char type = 'L';
    int64_t i = 0;    // B C I J S Z
    double d = 0.0;   // D F
    ObjectPtr obj;    // L [
};

struct Object {
    enum class Kind { String, Instance, Array, Enum, Class, ClassDesc };
    Kind kind = Kind::Instance;
    std::string str;  // String: UTF-8 text; Enum: constant name
    std::shared_ptr<ClassDesc> desc;
    std::vector<std::pair<std::string, Value>> fields;  // Instance: all classes, superclass first
    std::vector<Value> elements;                         // Array

    const Value* field(const std::string& name) const;
};

class Reader {
public:
    explicit Reader(std::vector<uint8_t> data);

    // readObject(): nullptr for a serialized null.
    ObjectPtr readObject();
    // readObject() that must be a String (or null -> "").
    std::string readString();

    int8_t readByte();
    bool readBoolean();
    int16_t readShort();
    int32_t readInt();
    int64_t readLong();
    float readFloat();
    double readDouble();
    void readFully(uint8_t* dst, size_t n);

private:
    std::vector<uint8_t> data_;
    size_t pos_ = 0;
    size_t blockRemaining_ = 0;
    std::vector<ObjectPtr> handles_;

    uint8_t raw8();
    uint16_t raw16();
    uint32_t raw32();
    uint64_t raw64();
    std::string rawUtf();
    uint8_t peekRaw() const;
    uint8_t data8();  // block-data byte (top-level primitives)

    ObjectPtr readContent();
    std::shared_ptr<ClassDesc> readClassDesc();
    std::shared_ptr<ClassDesc> readClassDescBody(uint8_t tc);
    void readClassData(Object& obj, const std::shared_ptr<ClassDesc>& desc);
    Value readFieldValue(char type);
    void skipAnnotation();
    ObjectPtr handleAt(uint32_t handle) const;
    void assign(const ObjectPtr& o) { handles_.push_back(o); }
};

class Writer {
public:
    Writer();

    void writeByte(int8_t v);
    void writeBoolean(bool v) { writeByte(v ? 1 : 0); }
    void writeShort(int16_t v);
    void writeInt(int32_t v);
    void writeLong(int64_t v);
    void writeFloat(float v);
    void write(const uint8_t* data, size_t n);

    // writeObject(String). UTF-8 input, written as Java modified UTF-8.
    void writeString(const std::string& utf8);

    // writeObject() of an instance of a Serializable class with only int fields.
    struct IntField {
        std::string name;
        int32_t value;
    };
    void writeIntObject(const std::string& className, int64_t serialVersionUID, const std::vector<IntField>& fields);

    // Flushes block data and returns the stream (ObjectOutputStream.close()).
    std::vector<uint8_t> finish();

private:
    std::vector<uint8_t> out_;
    std::vector<uint8_t> block_;

    void flushBlock();
    void raw8(uint8_t v) { out_.push_back(v); }
    void raw16(uint16_t v);
    void raw32(uint32_t v);
    void raw64(uint64_t v);
    void rawUtf(const std::string& modifiedUtf8);
};

// UTF-8 <-> Java modified UTF-8 (U+0000 as C0 80, supplementary characters as surrogate pairs).
std::string toModifiedUtf8(const std::string& utf8);
std::string fromModifiedUtf8(const std::string& mutf8);

} // namespace odv::javaser
