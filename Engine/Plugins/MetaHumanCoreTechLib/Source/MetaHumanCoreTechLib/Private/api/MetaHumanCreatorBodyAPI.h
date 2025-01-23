// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Defs.h"

#include <arrayview/ArrayView.h>
#include <arrayview/StringView.h>

#include <memory>

namespace dna
{

class Reader;
class Writer;

} // namespace dna

namespace TITAN_API_NAMESPACE
{

class MetaHumanCreatorBodyAPI : public std::enable_shared_from_this<MetaHumanCreatorBodyAPI>
{
public:
    class State;

public:
    ~MetaHumanCreatorBodyAPI();
    MetaHumanCreatorBodyAPI(MetaHumanCreatorBodyAPI&&) = delete;
    MetaHumanCreatorBodyAPI(const MetaHumanCreatorBodyAPI&) = delete;
    MetaHumanCreatorBodyAPI& operator=(MetaHumanCreatorBodyAPI&&) = delete;
    MetaHumanCreatorBodyAPI& operator=(const MetaHumanCreatorBodyAPI&) = delete;

    static std::shared_ptr<const MetaHumanCreatorBodyAPI> TITAN_API CreateMHCBodyApi(const dna::Reader* PCABodyModel);

    TITAN_API std::shared_ptr<State> CreateState() const;

    TITAN_API bool GetVertex(const float* InVertices, int DNAVertexIndex, float OutVertexXYZ[3]) const;

    TITAN_API void Evaluate(State& State) const;
    TITAN_API void EvaluateConstraintRange(const State& state, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues) const;
    TITAN_API void StateToDna(const State& State, dna::Reader* TemplateDnaReader, dna::Writer* InOutDnaWriter) const;

private:
    MetaHumanCreatorBodyAPI();

    struct Private;
    Private* m{};
};

class TITAN_API MetaHumanCreatorBodyAPI::State
{
public:
    ~State();
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

	std::shared_ptr<State> Clone() const;

    av::ConstArrayView<float> GetMesh() const;
    av::ConstArrayView<float> GetNeutralJointDeltas() const;
    av::ConstArrayView<float> GetMeasurements() const;
    av::ConstArrayView<float> GetPose() const;

    av::ConstArrayView<float> GetContourVertices(int ConstraintIndex) const;

    av::ConstArrayView<int> GetVertexPositionConstraintIndices() const;
    av::ConstArrayView<float> GetVertexPositionConstraintTargets() const;

    int GetConstraintNum() const;
    av::StringView GetConstraintName(int ConstraintIndex) const;

    bool GetConstraintTarget(int ConstraintIndex, float& OutTarget) const;
    bool SetConstraintTarget(int ConstraintIndex, float Target);
    bool RemoveConstraintTarget(int ConstraintIndex);

    bool SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z);
    bool RemoveVertexPositionConstraint(int VertexIndex);


private:
    State();
    State(const State&);

    struct Private;
    Private* m{};

private:
    friend class MetaHumanCreatorBodyAPI;
};

} // namespace TITAN_API_NAMESPACE
