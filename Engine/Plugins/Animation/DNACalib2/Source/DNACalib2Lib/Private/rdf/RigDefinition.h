// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Control.h"
#include "rdf/Descriptor.h"
#include "rdf/Expression.h"
#include "rdf/RBF.h"
#include "rdf/Shader.h"
#include "rdf/SparseMap.h"
#include "rdf/Symmetry.h"
#include "rdf/TypeDefs.h"
#include "rdf/types/Aliases.h"

#include <terse/types/Versioned.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <array>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace rdf {

template<typename Archive>
void load(Archive& archive, ControlType& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<ControlType>(tmp);
}

template<typename Archive>
void save(Archive& archive, ControlType& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, TranslationUnit& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<TranslationUnit>(tmp);
}

template<typename Archive>
void save(Archive& archive, TranslationUnit& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, RotationUnit& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<RotationUnit>(tmp);
}

template<typename Archive>
void save(Archive& archive, RotationUnit& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, Direction& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<Direction>(tmp);
}

template<typename Archive>
void save(Archive& archive, Direction& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, RotationSequence& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<RotationSequence>(tmp);
}

template<typename Archive>
void save(Archive& archive, RotationSequence& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, RotationDirection& value) {
    archive.label("value");
    std::int16_t tmp = {};
    archive(tmp);
    value = static_cast<RotationDirection>(tmp);
}

template<typename Archive>
void save(Archive& archive, RotationDirection& value) {
    archive.label("value");
    archive(static_cast<std::int16_t>(value));
}

template<typename Archive>
void load(Archive& archive, FaceWindingOrder& value) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    value = static_cast<FaceWindingOrder>(tmp);
}

template<typename Archive>
void save(Archive& archive, FaceWindingOrder& value) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(value));
}

template<typename Archive>
void load(Archive& archive, ShaderType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<ShaderType>(tmp);
}

template<typename Archive>
void save(Archive& archive, ShaderType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, ExpressionType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<ExpressionType>(tmp);
}

template<typename Archive>
void save(Archive& archive, ExpressionType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, DeformationType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<DeformationType>(tmp);
}

template<typename Archive>
void save(Archive& archive, DeformationType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, ExpressionFunctionType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<ExpressionFunctionType>(tmp);
}

template<typename Archive>
void save(Archive& archive, ExpressionFunctionType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, SymmetrySide& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<SymmetrySide>(tmp);
}

template<typename Archive>
void save(Archive& archive, SymmetrySide& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, JointAttributeType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<JointAttributeType>(tmp);
}

template<typename Archive>
void save(Archive& archive, JointAttributeType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, JointAttributeRepresentation& repr) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    repr = static_cast<JointAttributeRepresentation>(tmp);
}

template<typename Archive>
void save(Archive& archive, JointAttributeRepresentation& repr) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(repr));
}

template<typename Archive>
void load(Archive& archive, RBFSolverType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<RBFSolverType>(tmp);
}

template<typename Archive>
void save(Archive& archive, RBFSolverType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, RBFFunctionType& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<RBFFunctionType>(tmp);
}

template<typename Archive>
void save(Archive& archive, RBFFunctionType& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename Archive>
void load(Archive& archive, RBFDistanceMethod& type) {
    archive.label("value");
    std::uint16_t tmp = {};
    archive(tmp);
    type = static_cast<RBFDistanceMethod>(tmp);
}

template<typename Archive>
void save(Archive& archive, RBFDistanceMethod& type) {
    archive.label("value");
    archive(static_cast<std::uint16_t>(type));
}

template<typename T>
struct ExpectedValue {
    T expected;
    T got;

    explicit ExpectedValue(const T& value) :
        expected{value},
        got{} {
    }

    template<class Archive>
    void load(Archive& archive) {
        archive.label("value");
        archive(got);
    }

    template<class Archive>
    void save(Archive& archive) {
        archive.label("value");
        archive(expected);
    }

    bool matches() const {
        return (expected == got);
    }
};

template<std::size_t Size>
struct Signature {
    using SignatureValueType = std::array<char, Size>;

    ExpectedValue<SignatureValueType> value;

    explicit Signature(SignatureValueType bytes) :
        value{bytes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("data");
        archive(value);
    }

    bool matches() const {
        return value.matches();
    }
};

static constexpr std::uint32_t rev(std::uint16_t generation, std::uint16_t version) {
    return (static_cast<std::uint32_t>(generation) << 16u) + static_cast<std::uint32_t>(version);
}

enum FileVersion : std::uint64_t {
    unknown = 0u,
    v14 = rev(1, 4),
    v15 = rev(1, 5),
    latest = v15
};

struct Version {
    ExpectedValue<std::uint16_t> generation;
    ExpectedValue<std::uint16_t> version;

    Version(std::uint16_t generation_, std::uint16_t version_) :
        generation{generation_},
        version{version_} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("generation");
        archive(generation);
        archive.label("version");
        archive(version);
    }

    bool matches() const {
        return (generation.matches() && version.matches());
    }

    FileVersion loadedVersion() const {
        return static_cast<FileVersion>(rev(generation.got, version.got));
    }

    FileVersion savedVersion() const {
        return static_cast<FileVersion>(rev(generation.expected, version.expected));
    }

    bool supported() const {
        const auto loaded = loadedVersion();
        return (loaded >= FileVersion::v14) && (loaded <= FileVersion::latest);
    }
};

struct Descriptor {
    TranslationUnit translationUnit;
    RotationUnit rotationUnit;
    Direction xAxis;
    Direction yAxis;
    Direction zAxis;
    String<char> dbComplexity;
    String<char> dbName;
    // Fields below were added in file format version 1.5; for older files
    // the constructor-initialized defaults are kept as is.
    RotationSequence rotationSequence;
    RotationDirection rotationSignX;
    RotationDirection rotationSignY;
    RotationDirection rotationSignZ;
    FaceWindingOrder faceWindingOrder;

    explicit Descriptor(MemoryResource* memRes) :
        translationUnit{TranslationUnit::cm},
        rotationUnit{RotationUnit::degrees},
        xAxis{Direction::left},
        yAxis{Direction::up},
        zAxis{Direction::front},
        dbComplexity{memRes},
        dbName{memRes},
        rotationSequence{RotationSequence::xyz},
        rotationSignX{RotationDirection::positive},
        rotationSignY{RotationDirection::positive},
        rotationSignZ{RotationDirection::positive},
        faceWindingOrder{FaceWindingOrder::ccw} {
    }

    template<class Archive>
    void load(Archive& archive, terse::Version<FileVersion::v14> /*unused*/) {
        archive.label("translationUnit");
        archive(translationUnit);
        archive.label("rotationUnit");
        archive(rotationUnit);
        archive.label("xAxis");
        archive(xAxis);
        archive.label("yAxis");
        archive(yAxis);
        archive.label("zAxis");
        archive(zAxis);
        archive.label("dbComplexity");
        archive(dbComplexity);
        archive.label("dbName");
        archive(dbName);
    }

    template<class Archive>
    void load(Archive& archive, terse::Version<FileVersion::v15> /*unused*/) {
        load(archive, terse::Version<FileVersion::v14>{});
        archive.label("rotationSequence");
        archive(rotationSequence);
        archive.label("rotationSignX");
        archive(rotationSignX);
        archive.label("rotationSignY");
        archive(rotationSignY);
        archive.label("rotationSignZ");
        archive(rotationSignZ);
        archive.label("faceWindingOrder");
        archive(faceWindingOrder);
    }

    template<class Archive>
    void save(Archive& archive, terse::Version<FileVersion::v14> /*unused*/) {
        archive.label("translationUnit");
        archive(translationUnit);
        archive.label("rotationUnit");
        archive(rotationUnit);
        archive.label("xAxis");
        archive(xAxis);
        archive.label("yAxis");
        archive(yAxis);
        archive.label("zAxis");
        archive(zAxis);
        archive.label("dbComplexity");
        archive(dbComplexity);
        archive.label("dbName");
        archive(dbName);
    }

    template<class Archive>
    void save(Archive& archive, terse::Version<FileVersion::v15> /*unused*/) {
        save(archive, terse::Version<FileVersion::v14>{});
        archive.label("rotationSequence");
        archive(rotationSequence);
        archive.label("rotationSignX");
        archive(rotationSignX);
        archive.label("rotationSignY");
        archive(rotationSignY);
        archive.label("rotationSignZ");
        archive(rotationSignZ);
        archive.label("faceWindingOrder");
        archive(faceWindingOrder);
    }
};

struct Control {
    String<char> name;
    ControlType type;
    bool isExportedToRig;
    float fromValue;
    float toValue;

    explicit Control(MemoryResource* memRes) :
        name{memRes},
        type{ControlType::Unspecified},
        isExportedToRig{},
        fromValue{},
        toValue{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("type");
        archive(type);
        archive.label("isExportedToRig");
        archive(isExportedToRig);
        archive.label("fromValue");
        archive(fromValue);
        archive.label("toValue");
        archive(toValue);
    }
};

struct ControlMapping {
    std::uint16_t inputIndex;
    std::uint16_t outputIndex;
    float fromValue;
    float toValue;
    float slopeValue;
    float cutValue;

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("inputIndex");
        archive(inputIndex);
        archive.label("outputIndex");
        archive(outputIndex);
        archive.label("fromValue");
        archive(fromValue);
        archive.label("toValue");
        archive(toValue);
        archive.label("slopeValue");
        archive(slopeValue);
        archive.label("cutValue");
        archive(cutValue);
    }
};

struct Joint {
    String<char> name;
    float colorR;
    float colorG;
    float colorB;
    float radius;

    explicit Joint(MemoryResource* memRes) :
        name{memRes},
        colorR{},
        colorG{},
        colorB{},
        radius{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("colorR");
        archive(colorR);
        archive.label("colorG");
        archive(colorG);
        archive.label("colorB");
        archive(colorB);
        archive.label("radius");
        archive(radius);
    }
};

struct JointGroup {
    String<char> name;
    DynArray<std::uint16_t> jointIndices;

    explicit JointGroup(MemoryResource* memRes) :
        name{memRes},
        jointIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("jointIndices");
        archive(jointIndices);
    }
};

struct TextureMap {
    String<char> name;
    std::uint16_t textureMapTypeIndex;
    bool isBase;

    explicit TextureMap(MemoryResource* memRes) :
        name{memRes},
        textureMapTypeIndex{},
        isBase{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("textureMapTypeIndex");
        archive(textureMapTypeIndex);
        archive.label("isBase");
        archive(isBase);
    }
};

struct ShaderParam {
    String<char> name;
    float value;

    explicit ShaderParam(MemoryResource* memRes) :
        name{memRes},
        value{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("value");
        archive(value);
    }
};

struct ShaderInput {
    String<char> name;
    std::uint16_t textureMapTypeIndex;

    explicit ShaderInput(MemoryResource* memRes) :
        name{memRes},
        textureMapTypeIndex{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("textureMapTypeIndex");
        archive(textureMapTypeIndex);
    }
};

struct Shader {
    String<char> name;
    ShaderType type;
    DynArray<std::uint16_t> paramIndices;
    DynArray<std::uint16_t> inputIndices;

    explicit Shader(MemoryResource* memRes) :
        name{memRes},
        type{ShaderType::Unspecified},
        paramIndices{memRes},
        inputIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("type");
        archive(type);
        archive.label("paramIndices");
        archive(paramIndices);
        archive.label("inputIndices");
        archive(inputIndices);
    }
};

struct Face {
    DynArray<std::uint32_t> vertexIndices;

    explicit Face(MemoryResource* memRes) :
        vertexIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("vertexIndices");
        archive(vertexIndices);
    }
};

struct Mesh {
    String<char> name;
    std::uint16_t shaderIndex;
    bool isExportedToRig;
    std::uint32_t vertexCount;
    std::uint32_t uvCount;
    Vector<Face> faces;
    std::uint16_t maxInfluencesPerVertex;
    std::uint16_t blendShapeChannelCount;

    explicit Mesh(MemoryResource* memRes) :
        name{memRes},
        shaderIndex{},
        isExportedToRig{},
        vertexCount{},
        uvCount{},
        faces{memRes},
        maxInfluencesPerVertex{},
        blendShapeChannelCount{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("shaderIndex");
        archive(shaderIndex);
        archive.label("isExportedToRig");
        archive(isExportedToRig);
        archive.label("vertexCount");
        archive(vertexCount);
        archive.label("uvCount");
        archive(uvCount);
        archive.label("faces");
        archive(faces);
        archive.label("maxInfluencesPerVertex");
        archive(maxInfluencesPerVertex);
        archive.label("blendShapeChannelCount");
        archive(blendShapeChannelCount);
    }
};

struct AnimatedMap {
    std::uint16_t textureMapIndex;
    DynArray<std::uint16_t> textureMaskIndices;

    explicit AnimatedMap(MemoryResource* memRes) :
        textureMapIndex{},
        textureMaskIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("textureMapIndex");
        archive(textureMapIndex);
        archive.label("textureMaskIndices");
        archive(textureMaskIndices);
    }
};

struct SplitJoints {
    std::uint16_t jointGroupIndex;
    float multiplier;
    float rotationX;
    float rotationY;
    float rotationZ;

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("jointGroupIndex");
        archive(jointGroupIndex);
        archive.label("multiplier");
        archive(multiplier);
        archive.label("rotationX");
        archive(rotationX);
        archive.label("rotationY");
        archive(rotationY);
        archive.label("rotationZ");
        archive(rotationZ);
    }
};

struct SplitMap {
    String<char> name;
    std::uint16_t meshIndex;
    // Index corresponds with vertex id, value is the weight how much the vertex belongs to the region denoted by the split
    // map
    DynArray<float> weights;

    explicit SplitMap(MemoryResource* memRes) :
        name{memRes},
        meshIndex{},
        weights{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("meshIndex");
        archive(meshIndex);
        archive.label("weights");
        archive(weights);
    }
};

struct SplitExpressionFunction {
    std::uint16_t sourceExpressionIndex;
    DynArray<std::uint16_t> splitMapIndices;
    DynArray<std::uint16_t> splitJointsIndices;

    explicit SplitExpressionFunction(MemoryResource* memRes) :
        sourceExpressionIndex{},
        splitMapIndices{memRes},
        splitJointsIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("sourceExpressionIndex");
        archive(sourceExpressionIndex);
        archive.label("splitMapIndices");
        archive(splitMapIndices);
        archive.label("splitJointsIndices");
        archive(splitJointsIndices);
    }
};

struct SubtractExpressionFunction {
    std::uint16_t minuendExpressionIndex;
    std::uint16_t subtrahendExpressionIndex;
    float minuendMultiplier;
    float subtrahendMultiplier;

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("minuendExpressionIndex");
        archive(minuendExpressionIndex);
        archive.label("subtrahendExpressionIndex");
        archive(subtrahendExpressionIndex);
        archive.label("minuendMultiplier");
        archive(minuendMultiplier);
        archive.label("subtrahendMultiplier");
        archive(subtrahendMultiplier);
    }
};

struct SumExpressionFunction {
    DynArray<std::uint16_t> expressionIndices;
    DynArray<float> multipliers;

    explicit SumExpressionFunction(MemoryResource* memRes) :
        expressionIndices{memRes},
        multipliers{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("expressionIndices");
        archive(expressionIndices);
        archive.label("multipliers");
        archive(multipliers);
    }
};

struct PhaseExpressionFunction {
    std::uint16_t sourceExpressionIndex;
    std::uint16_t sourceExpressionPhase;

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("sourceExpressionIndex");
        archive(sourceExpressionIndex);
        archive.label("sourceExpressionPhase");
        archive(sourceExpressionPhase);
    }
};

struct Expression {
    String<char> name;
    ExpressionType type;
    bool exportedToRig;
    std::uint16_t phaseCount;
    std::uint16_t controlIndex;
    DynArray<std::uint16_t> animatedMapIndices;
    // These two arrays are kept in sync, each mesh index has it's deformation type listed under the same index in the
    // deformationTypes array
    DynArray<std::uint16_t> meshIndices;
    DynArray<DeformationType> deformationTypes;

    std::uint16_t functionIndex;
    ExpressionFunctionType functionType;

    DynArray<std::uint16_t> regionIndices;

    explicit Expression(MemoryResource* memRes) :
        name{memRes},
        type{ExpressionType::Unspecified},
        exportedToRig{false},
        phaseCount{},
        controlIndex{static_cast<std::uint16_t>(-1)},
        animatedMapIndices{memRes},
        meshIndices{memRes},
        deformationTypes{memRes},
        functionIndex{},
        functionType{ExpressionFunctionType::Unspecified},
        regionIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("type");
        archive(type);
        archive.label("exportedToRig");
        archive(exportedToRig);
        archive.label("phaseCount");
        archive(phaseCount);
        archive.label("controlIndex");
        archive(controlIndex);
        archive.label("animatedMapIndices");
        archive(animatedMapIndices);
        archive.label("meshIndices");
        archive(meshIndices);
        archive.label("deformationTypes");
        archive(deformationTypes);
        archive.label("functionIndex");
        archive(functionIndex);
        archive.label("functionType");
        archive(functionType);
        archive.label("regionIndices");
        archive(regionIndices);
    }
};

struct PSDDefinition {
    String<char> name;
    std::uint16_t layer;
    std::uint16_t complexExpressionIndex;
    std::uint16_t targetExpressionIndex;
    std::uint16_t correctiveExpressionIndex;

    explicit PSDDefinition(MemoryResource* memRes) :
        name{memRes},
        layer{},
        complexExpressionIndex{},
        targetExpressionIndex{},
        correctiveExpressionIndex{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("layer");
        archive(layer);
        archive.label("complexExpressionIndex");
        archive(complexExpressionIndex);
        archive.label("targetExpressionIndex");
        archive(targetExpressionIndex);
        archive.label("correctiveExpressionIndex");
        archive(correctiveExpressionIndex);
    }
};

struct PSDNet {
    String<char> name;
    DynArray<std::uint16_t> inputExpressionIndices;
    std::uint16_t outputExpressionIndex;
    DynArray<float> values;
    std::uint16_t psdDefinitionIndex;

    explicit PSDNet(MemoryResource* memRes) :
        name{memRes},
        inputExpressionIndices{memRes},
        outputExpressionIndex{},
        values{memRes},
        psdDefinitionIndex{} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("inputExpressionIndices");
        archive(inputExpressionIndices);
        archive.label("outputExpressionIndex");
        archive(outputExpressionIndex);
        archive.label("values");
        archive(values);
        archive.label("psdDefinitionIndex");
        archive(psdDefinitionIndex);
    }
};

struct LOD {
    DynArray<std::uint16_t> psdNetIndices;
    DynArray<std::uint16_t> jointIndices;
    DynArray<std::uint16_t> blendShapeChannelIndices;
    DynArray<std::uint16_t> animatedMapChannelIndices;
    DynArray<std::uint16_t> meshIndices;

    explicit LOD(MemoryResource* memRes) :
        psdNetIndices{memRes},
        jointIndices{memRes},
        blendShapeChannelIndices{memRes},
        animatedMapChannelIndices{memRes},
        meshIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("psdNetIndices");
        archive(psdNetIndices);
        archive.label("jointIndices");
        archive(jointIndices);
        archive.label("blendShapeChannelIndices");
        archive(blendShapeChannelIndices);
        archive.label("animatedMapChannelIndices");
        archive(animatedMapChannelIndices);
        archive.label("meshIndices");
        archive(meshIndices);
    }
};

struct MixRegion {
    String<char> name;
    DynArray<std::uint16_t> jointIndices;
    DynArray<float> jointWeights;
    DynArray<std::uint16_t> splitMapIndices;

    explicit MixRegion(MemoryResource* memRes) :
        name{memRes},
        jointIndices{memRes},
        jointWeights{memRes},
        splitMapIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("jointIndices");
        archive(jointIndices);
        archive.label("jointWeights");
        archive(jointWeights);
        archive.label("splitMapIndices");
        archive(splitMapIndices);
    }
};

struct SymmetryJoint {
    DynArray<std::uint16_t> jointMapping;
    DynArray<SymmetrySide> jointSide;

    explicit SymmetryJoint(MemoryResource* memRes) :
        jointMapping{memRes},
        jointSide{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("jointMapping");
        archive(jointMapping);
        archive.label("jointSide");
        archive(jointSide);
    }
};

struct SymmetryMesh {
    std::uint16_t meshIndex;
    DynArray<std::uint32_t> vertexMapping;
    DynArray<SymmetrySide> vertexSide;

    explicit SymmetryMesh(MemoryResource* memRes) :
        meshIndex{},
        vertexMapping{memRes},
        vertexSide{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("meshIndex");
        archive(meshIndex);
        archive.label("vertexMapping");
        archive(vertexMapping);
        archive.label("vertexSide");
        archive(vertexSide);
    }
};

struct RBFSolver {
    String<char> name;
    RBFSolverType solverType;
    RBFDistanceMethod distanceMethod;
    RBFFunctionType functionType;
    DynArray<std::uint16_t> inputJointIndices;
    DynArray<JointAttributeType> inputJointAttributes;
    DynArray<JointAttributeRepresentation> inputJointAttributeRepresentations;
    DynArray<std::uint16_t> outputPoseIndices;

    explicit RBFSolver(MemoryResource* memRes) :
        name{memRes},
        solverType{RBFSolverType::Unspecified},
        distanceMethod{RBFDistanceMethod::Unspecified},
        functionType{RBFFunctionType::Unspecified},
        inputJointIndices{memRes},
        inputJointAttributes{memRes},
        inputJointAttributeRepresentations{memRes},
        outputPoseIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("solverType");
        archive(solverType);
        archive.label("distanceMethod");
        archive(distanceMethod);
        archive.label("functionType");
        archive(functionType);
        archive.label("inputJointIndices");
        archive(inputJointIndices);
        archive.label("inputJointAttributes");
        archive(inputJointAttributes);
        archive.label("inputJointAttributeRepresentations");
        archive(inputJointAttributeRepresentations);
        archive.label("outputPoseIndices");
        archive(outputPoseIndices);
    }
};

struct RBFPose {
    String<char> name;
    DynArray<std::uint16_t> inputRawControlIndices;
    DynArray<std::uint16_t> outputExpressionIndices;

    explicit RBFPose(MemoryResource* memRes) :
        name{memRes},
        inputRawControlIndices{memRes},
        outputExpressionIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("name");
        archive(name);
        archive.label("inputRawControlIndices");
        archive(inputRawControlIndices);
        archive.label("outputExpressionIndices");
        archive(outputExpressionIndices);
    }
};

struct Twist {
    DynArray<std::uint16_t> inputJointIndices;
    DynArray<std::uint16_t> outputJointIndices;

    explicit Twist(MemoryResource* memRes) :
        inputJointIndices{memRes},
        outputJointIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("inputJointIndices");
        archive(inputJointIndices);
        archive.label("outputJointIndices");
        archive(outputJointIndices);
    }
};

struct Swing {
    DynArray<std::uint16_t> inputJointIndices;
    DynArray<std::uint16_t> outputJointIndices;

    explicit Swing(MemoryResource* memRes) :
        inputJointIndices{memRes},
        outputJointIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("inputJointIndices");
        archive(inputJointIndices);
        archive.label("outputJointIndices");
        archive(outputJointIndices);
    }
};

struct SkinTransferMapping {
    std::uint16_t targetJointIndex;
    DynArray<std::uint16_t> sourceJointIndices;

    explicit SkinTransferMapping(MemoryResource* memRes) :
        targetJointIndex{},
        sourceJointIndices{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("targetJointIndex");
        archive(targetJointIndex);
        archive.label("sourceJointIndices");
        archive(sourceJointIndices);
    }
};

struct SkinTransfer {
    std::uint16_t geometryMeshIndex;
    std::uint16_t targetMeshIndex;
    std::uint16_t sourceMeshIndex;
    Vector<SkinTransferMapping> mappings;

    explicit SkinTransfer(MemoryResource* memRes) :
        geometryMeshIndex{},
        targetMeshIndex{},
        sourceMeshIndex{},
        mappings{memRes} {
    }

    template<class Archive>
    void serialize(Archive& archive) {
        archive.label("geometryMeshIndex");
        archive(geometryMeshIndex);
        archive.label("targetMeshIndex");
        archive(targetMeshIndex);
        archive.label("sourceMeshIndex");
        archive(sourceMeshIndex);
        archive.label("mappings");
        archive(mappings);
    }
};

struct RigDefinition {
    Signature<3> signature{{'R', 'D', 'F'}};
    Version version{1, 5};
    Descriptor descriptor;
    Vector<Control> guiControls;
    Vector<Control> controls;
    Vector<ControlMapping> guiToRawMappings;
    Vector<Joint> joints;
    Vector<std::uint16_t> jointHierarchy;
    Vector<JointGroup> jointGroups;
    Vector<JointGroup> regions;
    Vector<String<char>> textureMaskNames;
    Vector<String<char>> textureMapTypeNames;
    Vector<TextureMap> textureMaps;
    Vector<ShaderParam> shaderParams;
    Vector<ShaderInput> shaderInputs;
    Vector<Shader> shaders;
    Vector<Mesh> meshes;
    Vector<AnimatedMap> animatedMaps;
    Vector<SplitJoints> splitJoints;
    Vector<SplitMap> splitMaps;
    Vector<SplitExpressionFunction> splitFunctions;
    Vector<SubtractExpressionFunction> subtractFunctions;
    Vector<SumExpressionFunction> sumFunctions;
    Vector<PhaseExpressionFunction> phaseFunctions;
    Vector<Expression> expressions;
    Vector<PSDDefinition> psdDefinitions;
    Vector<PSDNet> psdNets;
    Vector<LOD> lods;
    Vector<MixRegion> mixRegions;
    SymmetryJoint symmetryJoint;
    Vector<SymmetryMesh> symmetryMeshes;
    Vector<RBFSolver> rbfSolvers;
    Vector<RBFPose> rbfPoses;
    Vector<Twist> twists;
    Vector<Swing> swings;
    Vector<SkinTransfer> skinTransfers;
    Signature<3> eof{{'F', 'D', 'R'}};

    explicit RigDefinition(MemoryResource* memRes) :
        descriptor{memRes},
        guiControls{memRes},
        controls{memRes},
        guiToRawMappings{memRes},
        joints{memRes},
        jointHierarchy{memRes},
        jointGroups{memRes},
        regions{memRes},
        textureMaskNames{memRes},
        textureMapTypeNames{memRes},
        textureMaps{memRes},
        shaderParams{memRes},
        shaderInputs{memRes},
        shaders{memRes},
        meshes{memRes},
        animatedMaps{memRes},
        splitJoints{memRes},
        splitMaps{memRes},
        splitFunctions{memRes},
        subtractFunctions{memRes},
        sumFunctions{memRes},
        phaseFunctions{memRes},
        expressions{memRes},
        psdDefinitions{memRes},
        psdNets{memRes},
        lods{memRes},
        mixRegions{memRes},
        symmetryJoint{memRes},
        symmetryMeshes{memRes},
        rbfSolvers{memRes},
        rbfPoses{memRes},
        twists{memRes},
        swings{memRes},
        skinTransfers{memRes} {
    }

    template<class Archive>
    void load(Archive& archive) {
        archive.label("signature");
        archive(signature);
        archive.label("version");
        archive(version);
        if (signature.matches() && version.supported()) {
            archive.label("descriptor");
            if (version.loadedVersion() >= FileVersion::v15) {
                archive(terse::versioned(descriptor, terse::Version<FileVersion::v15>{}));
            } else {
                archive(terse::versioned(descriptor, terse::Version<FileVersion::v14>{}));
            }
            archive.label("guiControls");
            archive(guiControls);
            archive.label("controls");
            archive(controls);
            archive.label("guiToRawMappings");
            archive(guiToRawMappings);
            archive.label("joints");
            archive(joints);
            archive.label("jointHierarchy");
            archive(jointHierarchy);
            archive.label("jointGroups");
            archive(jointGroups);
            archive.label("regions");
            archive(regions);
            archive.label("textureMaskNames");
            archive(textureMaskNames);
            archive.label("textureMapTypeNames");
            archive(textureMapTypeNames);
            archive.label("textureMaps");
            archive(textureMaps);
            archive.label("shaderParams");
            archive(shaderParams);
            archive.label("shaderInputs");
            archive(shaderInputs);
            archive.label("shaders");
            archive(shaders);
            archive.label("meshes");
            archive(meshes);
            archive.label("animatedMaps");
            archive(animatedMaps);
            archive.label("splitJoints");
            archive(splitJoints);
            archive.label("splitMaps");
            archive(splitMaps);
            archive.label("splitFunctions");
            archive(splitFunctions);
            archive.label("subtractFunctions");
            archive(subtractFunctions);
            archive.label("sumFunctions");
            archive(sumFunctions);
            archive.label("phaseFunctions");
            archive(phaseFunctions);
            archive.label("expressions");
            archive(expressions);
            archive.label("psdDefinitions");
            archive(psdDefinitions);
            archive.label("psdNets");
            archive(psdNets);
            archive.label("lods");
            archive(lods);
            archive.label("mixRegions");
            archive(mixRegions);
            archive.label("symmetryJoint");
            archive(symmetryJoint);
            archive.label("symmetryMeshes");
            archive(symmetryMeshes);
            archive.label("rbfSolvers");
            archive(rbfSolvers);
            archive.label("rbfPoses");
            archive(rbfPoses);
            archive.label("twists");
            archive(twists);
            archive.label("swings");
            archive(swings);
            archive.label("skinTransfers");
            archive(skinTransfers);
            archive.label("eof");
            archive(eof);
        }
    }

    template<class Archive>
    void save(Archive& archive) {
        archive.label("signature");
        archive(signature);
        archive.label("version");
        archive(version);
        archive.label("descriptor");
        // Dispatch on the version being written, so that deliberately downgraded
        // instances (e.g. test fixtures) produce a faithful older-layout stream.
        if (version.savedVersion() >= FileVersion::v15) {
            archive(terse::versioned(descriptor, terse::Version<FileVersion::v15>{}));
        } else {
            archive(terse::versioned(descriptor, terse::Version<FileVersion::v14>{}));
        }
        archive.label("guiControls");
        archive(guiControls);
        archive.label("controls");
        archive(controls);
        archive.label("guiToRawMappings");
        archive(guiToRawMappings);
        archive.label("joints");
        archive(joints);
        archive.label("jointHierarchy");
        archive(jointHierarchy);
        archive.label("jointGroups");
        archive(jointGroups);
        archive.label("regions");
        archive(regions);
        archive.label("textureMaskNames");
        archive(textureMaskNames);
        archive.label("textureMapTypeNames");
        archive(textureMapTypeNames);
        archive.label("textureMaps");
        archive(textureMaps);
        archive.label("shaderParams");
        archive(shaderParams);
        archive.label("shaderInputs");
        archive(shaderInputs);
        archive.label("shaders");
        archive(shaders);
        archive.label("meshes");
        archive(meshes);
        archive.label("animatedMaps");
        archive(animatedMaps);
        archive.label("splitJoints");
        archive(splitJoints);
        archive.label("splitMaps");
        archive(splitMaps);
        archive.label("splitFunctions");
        archive(splitFunctions);
        archive.label("subtractFunctions");
        archive(subtractFunctions);
        archive.label("sumFunctions");
        archive(sumFunctions);
        archive.label("phaseFunctions");
        archive(phaseFunctions);
        archive.label("expressions");
        archive(expressions);
        archive.label("psdDefinitions");
        archive(psdDefinitions);
        archive.label("psdNets");
        archive(psdNets);
        archive.label("lods");
        archive(lods);
        archive.label("mixRegions");
        archive(mixRegions);
        archive.label("symmetryJoint");
        archive(symmetryJoint);
        archive.label("symmetryMeshes");
        archive(symmetryMeshes);
        archive.label("rbfSolvers");
        archive(rbfSolvers);
        archive.label("rbfPoses");
        archive(rbfPoses);
        archive.label("twists");
        archive(twists);
        archive.label("swings");
        archive(swings);
        archive.label("skinTransfers");
        archive(skinTransfers);
        archive.label("eof");
        archive(eof);
    }
};

}  // namespace rdf
