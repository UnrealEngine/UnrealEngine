// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCreatorBodyAPI.h"
#include <Common.h>

#include <bodyshapeeditor/BodyShapeEditor.h>
#include <memory>

using namespace TITAN_NAMESPACE;

namespace TITAN_API_NAMESPACE
{

struct MetaHumanCreatorBodyAPI::Private
{
    BodyShapeEditor ptr;
};

MetaHumanCreatorBodyAPI::MetaHumanCreatorBodyAPI()
    : m(new Private())
{}

MetaHumanCreatorBodyAPI::~MetaHumanCreatorBodyAPI()
{
    delete m;
}

struct MetaHumanCreatorBodyAPI::State::Private
{
    std::shared_ptr<const BodyShapeEditor::State> ptr;
};

MetaHumanCreatorBodyAPI::State::State()
    : m(new Private())
{}

MetaHumanCreatorBodyAPI::State::~State()
{
    delete m;
}

MetaHumanCreatorBodyAPI::State::State(const State& other)
    : m(new Private(*other.m))
{}

std::shared_ptr<const MetaHumanCreatorBodyAPI> MetaHumanCreatorBodyAPI::CreateMHCBodyApi(const dna::Reader* PCABodyModel)
{
    std::shared_ptr<MetaHumanCreatorBodyAPI> APIInstance(new MetaHumanCreatorBodyAPI);
    APIInstance->m->ptr.Init(PCABodyModel);
    return APIInstance;
}

std::shared_ptr<MetaHumanCreatorBodyAPI::State> MetaHumanCreatorBodyAPI::CreateState() const
{
    std::shared_ptr<MetaHumanCreatorBodyAPI::State> StateInstance { new MetaHumanCreatorBodyAPI::State() };
    StateInstance->m->ptr = m->ptr.CreateState();
    return StateInstance;
}

std::shared_ptr<MetaHumanCreatorBodyAPI::State> MetaHumanCreatorBodyAPI::State::Clone() const
{
    try
    {
        TITAN_RESET_ERROR;
        return std::shared_ptr<MetaHumanCreatorBodyAPI::State>(new MetaHumanCreatorBodyAPI::State(*this));
    }
    catch (const std::exception& e)
    {
        TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to clone state: {}", e.what()).c_str());
        return nullptr;
    }
}

bool MetaHumanCreatorBodyAPI::GetVertex(const float* InVertices, int DNAVertexIndex, float OutVertexXYZ[3]) const
{
    try
    {
        TITAN_RESET_ERROR;
        av::ConstArrayView<int> BodyToCombinedMapping = m->ptr.GetBodyToCombinedMapping();
        int CombinedIndex = BodyToCombinedMapping[DNAVertexIndex];
        for (int k = 0; k < 3; ++k)
        {
            OutVertexXYZ[k] = InVertices[3 * CombinedIndex + k];
        }
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to get vertex: {}", e.what());
    }
}

void MetaHumanCreatorBodyAPI::Evaluate(State& State) const
{
    m->ptr.Solve(*State.m->ptr);
}

void MetaHumanCreatorBodyAPI::EvaluateConstraintRange(const State& State, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues) const
{
    m->ptr.EvaluateConstraintRange(*State.m->ptr, MinValues, MaxValues);
}

void MetaHumanCreatorBodyAPI::StateToDna(const State& /**/, dna::Reader* /**/, dna::Writer* /**/) const
{}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetMesh() const
{
    return m->ptr->GetMesh().Vertices();
}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetNeutralJointDeltas() const
{
    return m->ptr->GetNeutralJointDeltas().Value();
}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetMeasurements() const
{
    return m->ptr->GetNamedConstraintMeasurements();
}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetPose() const
{
    return m->ptr->GetPose().Value();
}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetContourVertices(int ConstraintIndex) const
{
    return m->ptr->GetContourVertices(ConstraintIndex);
}

av::ConstArrayView<int> MetaHumanCreatorBodyAPI::State::GetVertexPositionConstraintIndices() const
{
    return m->ptr->GetVertexPositionConstraintIndices();
}

av::ConstArrayView<float> MetaHumanCreatorBodyAPI::State::GetVertexPositionConstraintTargets() const
{
    return m->ptr->GetVertexPositionConstraintTargets();
}

int MetaHumanCreatorBodyAPI::State::GetConstraintNum() const
{
    return m->ptr->GetConstraintNum();
}

av::StringView MetaHumanCreatorBodyAPI::State::GetConstraintName(int ConstraintIndex) const
{
    return m->ptr->GetConstraintName(ConstraintIndex);
}

bool MetaHumanCreatorBodyAPI::State::GetConstraintTarget(int ConstraintIndex, float& OutTarget) const
{
    return m->ptr->GetConstraintTarget(ConstraintIndex, OutTarget);
}

bool MetaHumanCreatorBodyAPI::State::SetConstraintTarget(int ConstraintIndex, float Target)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newBodyShapeState = std::make_shared<BodyShapeEditor::State>(*m->ptr);

        newBodyShapeState->SetConstraintTarget(ConstraintIndex, Target);

        m->ptr = newBodyShapeState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to set target constraint: {}", e.what());
    }
}

bool MetaHumanCreatorBodyAPI::State::RemoveConstraintTarget(int ConstraintIndex)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newBodyShapeState = std::make_shared<BodyShapeEditor::State>(*m->ptr);

        newBodyShapeState->RemoveConstraintTarget(ConstraintIndex);

        m->ptr = newBodyShapeState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to remove target constraint: {}", e.what());
    }
}

bool MetaHumanCreatorBodyAPI::State::SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newBodyShapeState = std::make_shared<BodyShapeEditor::State>(*m->ptr);

        newBodyShapeState->SetVertexPositionConstraint(VertexIndex, X, Y, Z);

        m->ptr = newBodyShapeState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to set vertex position constraint: {}", e.what());
    }
}

bool MetaHumanCreatorBodyAPI::State::RemoveVertexPositionConstraint(int VertexIndex)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newBodyShapeState = std::make_shared<BodyShapeEditor::State>(*m->ptr);

        newBodyShapeState->RemoveVertexPositionConstraint(VertexIndex);

        m->ptr = newBodyShapeState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to remove vertex position constraint: {}", e.what());
    }
}

} // namespace TITAN_API_NAMESPACE
