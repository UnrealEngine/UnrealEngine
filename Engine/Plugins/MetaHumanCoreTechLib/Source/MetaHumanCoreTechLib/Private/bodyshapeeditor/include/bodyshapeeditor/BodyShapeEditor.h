// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "bodyshapeeditor/Contour.h"
#include "trio/Stream.h"
#include <carbon/common/Defs.h>
#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>
#include <rig/BodyLogic.h>
#include <rig/BodyGeometry.h>
#include <nls/DiffData.h>
#include <nls/VectorVariable.h>
#include <nls/geometry/Mesh.h>
#include <dna/Reader.h>

#include <memory>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

class BodyShapeEditor
{
public:
    class State;

public:
    ~BodyShapeEditor();
    BodyShapeEditor();

    void Init(const dna::Reader* reader);
    void Init(std::shared_ptr<BodyLogic<float>> BodyLogic, std::shared_ptr<BodyGeometry<float>> BodyGeometry, av::ConstArrayView<Contour> contours);
 
    void SetBodyToCombinedMapping(av::ConstArrayView<int> bodyToCombinedMapping);
    av::ConstArrayView<int> GetBodyToCombinedMapping() const;

    void EvaluateConstraintRange(const State& state, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues) const;

    std::shared_ptr<State> CreateState() const;

    // std::shared_ptr<State> ReadState(trio::BoundedIOStream* InputStream);
    // void DumpState(trio::BoundedIOStream* OutputStream);

    void Solve(const State& State, float priorWeight = 1.0f, const int iterations = 2) const;

private:
    struct Private;
    Private* m;
};

class BodyShapeEditor::State
{
private:
    State();

public:
    ~State();
    State(const State&);

    const Mesh<float>& GetMesh() const;
    const DiffData<float>& GetNeutralJointDeltas() const;
    const Vector<float>& GetNamedConstraintMeasurements() const;
    const VectorVariable<float>& GetPose() const;

    av::ConstArrayView<float> GetContourVertices(int ConstraintIndex) const;

    av::ConstArrayView<int> GetVertexPositionConstraintIndices() const;
    av::ConstArrayView<float> GetVertexPositionConstraintTargets() const;

    void AddCircumferenceLength(av::StringView Name, int VertexIndex, float NormalX, float NormalY, float NormalZ, int NumRays = 32);
    void AddSampledLineLength(av::StringView Name, av::ConstArrayView<int> VertexIndices, float NormalX, float NormalY, float NormalZ, int NumRays = 32);
    void AddIndexedLineLength(av::StringView Name, av::ConstArrayView<int> VertexIndices);
    void AddAxisLength(av::StringView Name, int VertexIndexA, int VertexIndexB);
    void AddSemanticConstraint(av::StringView Name, av::ConstArrayView<float> weights);

    int GetConstraintNum() const;
    av::StringView GetConstraintName(int ConstraintIndex) const;

    bool GetConstraintTarget(int ConstraintIndex, float& OutTarget) const;
    void SetConstraintTarget(int ConstraintIndex, float Target);
    void RemoveConstraintTarget(int ConstraintIndex);

    void SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z);
    void RemoveVertexPositionConstraint(int VertexIndex);

    void SetParameterTargetOverride(av::ConstArrayView<int> ParameterIndices, av::ConstArrayView<float> ParameterTargets);

public:
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

private:
    friend BodyShapeEditor;
    struct Private;
    Private* m;
};

CARBON_NAMESPACE_END(TITAN_NAMESPACE)