// Copyright Epic Games, Inc. All Rights Reserved.

#include "bodyshapeeditor/BodyShapeEditor.h"
#include "bodyshapeeditor/Contour.h"

#include "arrayview/ArrayView.h"
#include <rig/BodyGeometry.h>
#include <rig/BodyLogic.h>
#include <rig/SymmetricControls.h>
#include <carbon/common/Defs.h>
#include <nls/Context.h>
#include <nls/Cost.h>
#include <nls/BoundedVectorVariable.h>
#include <nls/DiffData.h>
#include <nls/math/Math.h>
#include <nls/VectorVariable.h>
#include <nls/functions/LimitConstraintFunction.h>
#include <nls/functions/ProjectionConstraintFunction.h>
#include <nls/functions/AxisConstraintFunction.h>
#include <nls/functions/LengthConstraintFunction.h>
#include <nls/functions/SubtractFunction.h>
#include <nls/geometry/Mesh.h>
#include <nls/solver/SimpleGaussNewtonSolver.h>

#include <Eigen/src/Core/Matrix.h>
#include <carbon/geometry/AABBTree.h>
#include <carbon/io/JsonIO.h>


#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)


struct BodyShapeEditor::State::Private
{
    VectorVariable<float> CurrentPose{ 0u };
    Mesh<float> RigMesh;
    DiffData<float> JointDiff{ nullptr, 0u };
    std::vector<int> UsedVertexIndices;
    std::vector<Contour> Constraints;
    std::vector<std::vector<float>> ContourPoints;
    bool useSymmetry = true;
    Vector<float> ConstraintMeasurements;
    std::vector<std::pair<int, float>> TargetMeasurements;
    std::vector<int> TargetParameterIndices;
    std::vector<float> TargetParameterValues;
};

BodyShapeEditor::State::State() : m{new Private()}
{}

BodyShapeEditor::State::~State()
{
    delete m;
}

BodyShapeEditor::State::State(const State& other)
	: m(new Private())
{
	m->CurrentPose.Set(other.m->CurrentPose.Value());
	m->RigMesh = other.m->RigMesh;
	m->JointDiff = other.m->JointDiff.Clone();
	m->UsedVertexIndices = other.m->UsedVertexIndices;
	m->Constraints = other.m->Constraints;
	m->ContourPoints = other.m->ContourPoints;
	m->useSymmetry = other.m->useSymmetry;
	m->ConstraintMeasurements = other.m->ConstraintMeasurements;
	m->TargetMeasurements = other.m->TargetMeasurements;
	m->TargetParameterIndices = other.m->TargetParameterIndices;
	m->TargetParameterValues = other.m->TargetParameterValues;
}

const VectorVariable<float>& BodyShapeEditor::State::GetPose() const
{ return m->CurrentPose; }

const Mesh<float>& BodyShapeEditor::State::GetMesh() const
{ return { m->RigMesh }; }

const DiffData<float>& BodyShapeEditor::State::GetNeutralJointDeltas() const
{ return { m->JointDiff }; }

const Vector<float>& BodyShapeEditor::State::GetNamedConstraintMeasurements() const
{
    if (m->ConstraintMeasurements.size() == 0)
    {
        m->ConstraintMeasurements = Contour::GetContourMeasurements(m->Constraints, m->RigMesh.Vertices(), m->CurrentPose.Value());
    }
    return m->ConstraintMeasurements;
}

av::ConstArrayView<int> BodyShapeEditor::State::GetVertexPositionConstraintIndices() const
{ return {}; }

av::ConstArrayView<float> BodyShapeEditor::State::GetVertexPositionConstraintTargets() const
{ return {}; }

av::ConstArrayView<float> BodyShapeEditor::State::GetContourVertices(int ConstraintIndex) const
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    auto& contour = m->Constraints[ConstraintIndex];
    if (contour.type == Contour::Axis)
    {
        contour.ContourPoints.resize(6);
        // axis measurement
        int MinVertexIndex = contour.vertexId[0] != -1 ? contour.vertexId[0] : m->RigMesh.Vertices().row(2).minCoeff();
        int MaxVertexIndex = contour.vertexId[1] != -1 ? contour.vertexId[1] : m->RigMesh.Vertices().row(2).maxCoeff();
        contour.ContourPoints[2] = m->RigMesh.Vertices().row(2)[MinVertexIndex];
        contour.ContourPoints[5] = m->RigMesh.Vertices().row(2)[MaxVertexIndex];
    }
    else
    {
        contour.ContourPoints.resize(contour.BarycentricPoints.size() * 3);
        for (size_t j = 0; j < contour.BarycentricPoints.size(); j++)
        {
            const auto Vertex = contour.BarycentricPoints[j].Evaluate<3>(m->RigMesh.Vertices());
            contour.ContourPoints[j * 3 + 0] = Vertex[0];
            contour.ContourPoints[j * 3 + 1] = Vertex[1];
            contour.ContourPoints[j * 3 + 2] = Vertex[2];
        }
    }
    return contour.ContourPoints;
}

void BodyShapeEditor::State::AddCircumferenceLength(av::StringView Name, int VertexIndex, float NormalX, float NormalY, float NormalZ, int NumRays)
{
    Contour contour;
    contour.name.assign(Name.c_str());
    contour.vertexId.push_back(VertexIndex);
    contour.normal = { NormalX, NormalY, NormalZ };
    contour.numRays = NumRays;
    m->Constraints.push_back(contour);
}

void BodyShapeEditor::State::AddSampledLineLength(av::StringView Name,
                                                  av::ConstArrayView<int> VertexIndices,
                                                  float NormalX,
                                                  float NormalY,
                                                  float NormalZ,
                                                  int NumRays)
{
    Contour contour;
    contour.name.assign(Name.c_str());
    contour.vertexId.assign(VertexIndices.begin(), VertexIndices.end());
    contour.normal = { NormalX, NormalY, NormalZ };
    contour.numRays = NumRays;
    m->Constraints.push_back(contour);
}

void BodyShapeEditor::State::AddIndexedLineLength(av::StringView Name, av::ConstArrayView<int> VertexIndices)
{
    Contour contour;
    contour.name.assign(Name.c_str());
    contour.vertexId.assign(VertexIndices.begin(), VertexIndices.end());
    m->Constraints.push_back(contour);
}

void BodyShapeEditor::State::AddAxisLength(av::StringView Name, int VertexIndexA, int VertexIndexB)
{
    Contour contour;
    contour.name.assign(Name.c_str());
    contour.vertexId.push_back(VertexIndexA);
    contour.vertexId.push_back(VertexIndexB);
    m->Constraints.push_back(contour);
}

void BodyShapeEditor::State::AddSemanticConstraint(av::StringView Name, av::ConstArrayView<float> weights)
{
    Contour contour;
    contour.name.assign(Name.c_str());
    contour.weights = Eigen::Map<const Vector<float>>{ weights.data(), static_cast<Eigen::Index>(weights.size()) };
    m->Constraints.push_back(contour);
}

int BodyShapeEditor::State::GetConstraintNum() const
{
    return static_cast<int>(m->Constraints.size());
}

av::StringView BodyShapeEditor::State::GetConstraintName(int ConstraintIndex) const
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    return m->Constraints[ConstraintIndex].name;
}

bool BodyShapeEditor::State::GetConstraintTarget(int ConstraintIndex, float& OutTarget) const
{
    auto it = std::find_if(m->TargetMeasurements.begin(), m->TargetMeasurements.end(),
                           [ConstraintIndex](const std::pair<int, float>& el) {
        return el.first == ConstraintIndex;
    });

    if (it != m->TargetMeasurements.end())
    {
        OutTarget = it->second;
        return true;
    }

    return false;
}

void BodyShapeEditor::State::SetConstraintTarget(int ConstraintIndex, float Target)
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    std::pair<int, float> TargetMeasurement{ ConstraintIndex, Target };
    auto it = std::lower_bound(m->TargetMeasurements.begin(), m->TargetMeasurements.end(), TargetMeasurement,
                               [](const std::pair<int, float>& elA, const std::pair<int, float>& elB) {
        return elA.first < elB.first;
    });

    if (it != m->TargetMeasurements.end())
    {
        if (it->first == ConstraintIndex)
        {
            it->second = Target;
            return;
        }
    }
    m->TargetMeasurements.insert(it, TargetMeasurement);
}

void BodyShapeEditor::State::RemoveConstraintTarget(int ConstraintIndex)
{
    if (m->Constraints.size() <= ConstraintIndex)
    {
        CARBON_CRITICAL("Invalid ConstraintIndex");
    }
    auto it = std::find_if(m->TargetMeasurements.begin(), m->TargetMeasurements.end(),
                           [ConstraintIndex](const std::pair<int, float>& el) {
        return el.first == ConstraintIndex;
    });

    if (it != m->TargetMeasurements.end())
    {
        m->TargetMeasurements.erase(it);
    }
}

void BodyShapeEditor::State::SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z)
{
    CARBON_CRITICAL("SetVertexPositionConstraint not implemented");
    //Todo
    (void)VertexIndex;
    (void)X;
    (void)Y;
    (void)Z;
}

void BodyShapeEditor::State::RemoveVertexPositionConstraint(int VertexIndex)
{
    CARBON_CRITICAL("RemoveVertexPositionConstraint not implemented");
    //Todo
    (void)VertexIndex;
}

void BodyShapeEditor::State::SetParameterTargetOverride(av::ConstArrayView<int> ParameterIndices, av::ConstArrayView<float> ParameterTargets)
{
    m->TargetParameterIndices.assign(ParameterIndices.begin(), ParameterIndices.end());
    m->TargetParameterValues.assign(ParameterTargets.begin(), ParameterTargets.end());
}

struct BodyShapeEditor::Private
{
    std::unique_ptr<SymmetricControls<float>> symControls;
    std::shared_ptr<BodyLogic<float>> rigLogic;
    std::shared_ptr<BodyGeometry<float>> rigGeometry;
    std::vector<Contour> Constraints;
    std::vector<int> localIndices;
    std::vector<int> globalIndices;
    std::vector<int> bodyToCombinedMapping;
    Eigen::Matrix<int, 3, -1> meshTriangles;
    SparseMatrix<float> gwm;
};

BodyShapeEditor::~BodyShapeEditor()
{
    delete m;
}

BodyShapeEditor::BodyShapeEditor() : m{new Private()}
{}

std::shared_ptr<BodyShapeEditor::State> BodyShapeEditor::CreateState() const
{
    auto state = std::shared_ptr<State>(new State());
    state->m->CurrentPose = VectorVariable<float>{ Vector<float>::Zero(m->rigLogic->NumGUIControls()) };
    state->m->RigMesh.SetTriangles(m->meshTriangles);
    state->m->Constraints = m->Constraints;
    DiffData<float> guiControls = state->m->CurrentPose.Evaluate();
    const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
    const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);

    BodyGeometry<float>::State geometryState;
    m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, geometryState);
    state->m->RigMesh.SetVertices(geometryState.Vertices().Matrix());
    state->m->RigMesh.CalculateVertexNormals(true);
    Contour::UpdateContourPoints(state->m->RigMesh, state->m->Constraints);
    return state;
}

void BodyShapeEditor::Init(std::shared_ptr<BodyLogic<float>> bodyLogic,
                           std::shared_ptr<BodyGeometry<float>> bodyGeometry,
                           av::ConstArrayView<Contour> contours)
{
    m->rigLogic = bodyLogic;
    m->rigGeometry = bodyGeometry;

    m->Constraints.assign(contours.begin(), contours.end());
    m->localIndices.clear();
    m->globalIndices.clear();
    const std::vector<std::string>& controlNames = m->rigLogic->GuiControlNames();

    for (int i = 0; i < int(controlNames.size()); ++i)
    {
        const std::string& name = controlNames[i];
        if (name.find("global_") != name.npos)
        {
            m->globalIndices.emplace_back(i);
        }
        if (name.find("local_") != name.npos)
        {
            m->globalIndices.emplace_back(i);
        }
    }
    m->rigGeometry->GetMesh(0).Triangulate();
    m->meshTriangles = m->rigGeometry->GetMesh(0).Triangles();
    m->symControls = std::make_unique<SymmetricControls<float>>(*m->rigLogic);
    BoundedVectorVariable<float> pose { m->rigLogic->NumGUIControls() };
    Vector<float> guiWeight = Vector<float>::Zero(m->rigLogic->NumGUIControls());
    for (const auto& index : m->localIndices)
    {
        guiWeight[index] = 1.0f;
    }
    for (const auto& index : m->globalIndices)
    {
        guiWeight[index] = 0.33f;
    }
    m->gwm = SparseMatrix<float>(guiWeight.size(), guiWeight.size());
    m->gwm.setIdentity();
    m->gwm.diagonal() = guiWeight;
}

std::vector<int> ReadBodyToCombinedMapping(const std::string& jsonString)
{
    std::vector<int> bodyToCombinedMapping;
    const TITAN_NAMESPACE::JsonElement json = TITAN_NAMESPACE::ReadJson(jsonString);

    if (!json.Contains("body_to_combined"))
    {
        CARBON_CRITICAL("Invalid json file. Missing \"body_to_combined\" key in one or more element.");
    }

    bodyToCombinedMapping = json["body_to_combined"].Get<std::vector<int>>();

    return bodyToCombinedMapping;
}

void BodyShapeEditor::Init(const dna::Reader* reader)
{
    auto rigLogic = std::make_shared<BodyLogic<float>>();
    auto rigGeometry = std::make_shared<BodyGeometry<float>>();

    if (!rigLogic->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }
    if (!rigGeometry->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }

    const auto jsonStringView = reader->getMetaDataValue("pca_model");
    std::string jsonString { jsonStringView.data(), jsonStringView.size() };
    const std::vector<Contour> contours = Contour::FromJSON(jsonString);
    Init(rigLogic, rigGeometry, contours);

    const auto bodyToCombinedMapping = ReadBodyToCombinedMapping(jsonString);
    SetBodyToCombinedMapping(bodyToCombinedMapping);
}

void BodyShapeEditor::SetBodyToCombinedMapping(av::ConstArrayView<int> bodyToCombinedMapping)
{
    m->bodyToCombinedMapping.assign(bodyToCombinedMapping.begin(), bodyToCombinedMapping.end());
}

av::ConstArrayView<int> BodyShapeEditor::GetBodyToCombinedMapping() const
{
	return m->bodyToCombinedMapping;
}

void BodyShapeEditor::EvaluateConstraintRange(const State& State, av::ArrayView<float> MinValues, av::ArrayView<float> MaxValues) const
{
    const auto& Constraints = State.m->Constraints;
    if ((MinValues.size() != MaxValues.size()) || (MinValues.size() != Constraints.size()))
    {
        CARBON_CRITICAL("Output values buffer is not of right size");
    }
    const auto GetMeasurements = [&](const Vector<float>& pose) {
            const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(pose);
            const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);
            BodyGeometry<float>::State state;
            m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, state);
            return Contour::GetContourMeasurements(State.m->Constraints, state.Vertices().Matrix(), rawControls.Value());
        };
    Vector<float> minVals = Vector<float>::Constant(Constraints.size(), 1000000.0f);
    Vector<float> maxVals = Vector<float>::Constant(Constraints.size(), -1000000.0f);
    Vector<float> pose = Vector<float>::Zero(m->rigLogic->NumGUIControls());

    for (size_t i = 0; i < m->globalIndices.size(); i++)
    {
        pose.setZero();
        pose[m->globalIndices[i]] = 3.0f;
        Vector<float> measurements = GetMeasurements(pose);
        minVals = minVals.cwiseMin(measurements);
        maxVals = maxVals.cwiseMax(measurements);
        pose[m->globalIndices[i]] = -3.0f;
        measurements = GetMeasurements(pose);
        minVals = minVals.cwiseMin(measurements);
        maxVals = maxVals.cwiseMax(measurements);
    }

    std::copy_n(minVals.data(), minVals.size(), MinValues.data());
    std::copy_n(maxVals.data(), maxVals.size(), MaxValues.data());
}

void BodyShapeEditor::Solve(const State& State, float priorWeight, const int iterations) const
{
    State.m->ConstraintMeasurements.resize(0);
    Vector<float> paramWeight = Vector<float>::Zero(m->rigLogic->NumGUIControls());
    for (const auto ParamIndex : State.m->TargetParameterIndices)
    {
        paramWeight[ParamIndex] = 10.0f;
    }
    SparseMatrix<float> pwm(paramWeight.size(), paramWeight.size());
    pwm.setIdentity();
    pwm.diagonal() = paramWeight;
    // set up targets for length constraints
    std::vector<std::vector<BarycentricCoordinates<float>>> usedMeasurements;
    std::vector<float> usedTargets;
    std::vector<std::pair<int, float>> usedAxisMeasurements;
    std::vector<Vector<float>> usedSemanticWeights;
    std::vector<float> usedSemanticTargets;
    std::vector<bool> usedSemanticActive;

    for (const auto& keyValuePair : State.m->TargetMeasurements)
    {
        int ConstraintIndex = keyValuePair.first;
        float ConstraintWeight = keyValuePair.second;
        if (State.m->Constraints[ConstraintIndex].type == Contour::Axis)
        {
            usedAxisMeasurements.push_back(keyValuePair);
        }
        else if (State.m->Constraints[ConstraintIndex].type == Contour::Semantic)
        {
            usedSemanticWeights.emplace_back(State.m->Constraints[ConstraintIndex].weights);
            usedSemanticTargets.emplace_back(ConstraintWeight);
            usedSemanticActive.push_back(true);
        }
        else
        {
            usedMeasurements.emplace_back(State.m->Constraints[ConstraintIndex].BarycentricPoints);
            usedTargets.emplace_back(ConstraintWeight);
        }
    }

    Vector<float> targetVector = Eigen::Map<const Vector<float>>((const float*)usedTargets.data(), usedTargets.size());
    Vector<float> targetSemantic = Eigen::Map<const Vector<float>>((const float*)usedSemanticTargets.data(), usedSemanticTargets.size());

    // list of vertices that's being controlled
    std::vector<int> indices = State.m->UsedVertexIndices;

    // find lowest and highest vertex along z axis
    int minZIndex;
    int maxZIndex;
    m->rigGeometry->GetMesh(0).Vertices().row(2).minCoeff(&minZIndex);
    m->rigGeometry->GetMesh(0).Vertices().row(2).maxCoeff(&maxZIndex);

    indices.push_back(minZIndex);
    indices.push_back(maxZIndex);

    BodyGeometry<float>::State geometryState;
    VectorVariable<float> v{ 0 };

    if (State.m->useSymmetry)
    {
        v = VectorVariable<float>(m->symControls->NumSolveControls());
        v.Set(m->symControls->GuiToSymmetricControls(State.m->CurrentPose.Value()));
    }
    else
    {
        v = VectorVariable<float>(State.m->CurrentPose.Value().size());
        v.Set(State.m->CurrentPose.Value());
    }

    // define cost function
    std::function<Cost<float>(Context<float>*)> costFunction = [&](Context<float>* context) {
            Cost<float> cost;
            DiffData<float> guiControls = v.Evaluate(context);
            if (State.m->useSymmetry)
            {
                guiControls = m->symControls->EvaluateSymmetricControls(guiControls);
            }
            const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
            const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);
            // add limit constraints
            cost.Add(LimitConstraintFunction<float>::Evaluate(
                         guiControls, *m->rigLogic, 0.05f), 1.0f, "Limit");

            m->rigGeometry->EvaluateIndexedBodyGeometry(0, joints, rawControls, indices, geometryState);
            const DiffDataMatrix<float, 3, -1>& vertices = geometryState.Vertices();

            // evaluate length constraint if any
            if (targetVector.size() > 0)
            {
                DiffData<float> lengthTerm = LengthConstraintFunction<float, 3>::Evaluate(vertices, usedMeasurements, targetVector, 1.0f);
                cost.Add(std::move(lengthTerm), 1.0f, "Length", false);
            }

            // evaluate axis constraints
            for (const auto& indexValuePair : usedAxisMeasurements)
            {
                // axis measurement
                const auto index = indexValuePair.first;
                const auto targetLength = indexValuePair.second;
                int highPoint = maxZIndex;
                int lowPoint = minZIndex;
                if (State.m->Constraints[index].vertexId[0] != -1)
                {
                    lowPoint = State.m->Constraints[index].vertexId[0];
                }
                if (State.m->Constraints[index].vertexId[1] != -1)
                {
                    highPoint = State.m->Constraints[index].vertexId[1];
                }
                DiffData<float> axis = AxisConstraintFunction<float>::Evaluate(vertices, 2, lowPoint, highPoint, targetLength, 1.0f);
                cost.Add(std::move(axis), 1.0f, "Axis", false);
            }

            {
                DiffData<float> projectionTerm = ProjectionConstraintFunction<float>::Evaluate(rawControls,
                                                                                               usedSemanticWeights,
                                                                                               targetSemantic,
                                                                                               usedSemanticActive,
                                                                                               1.0f);
                cost.Add(std::move(projectionTerm), 10.0f, "semantic", false);
            }

            // add prior costs
            DiffData<float> guiWeightTerm = m->gwm * guiControls;
            cost.Add(std::move(guiWeightTerm), priorWeight, "prior", false);

            if (State.m->TargetParameterIndices.size() > 0u)
            {
                // evaluate target constraints
                Vector<float> params = guiControls.Value();
                for (int i = 0; i < State.m->TargetParameterIndices.size(); i++)
                {
                    params[State.m->TargetParameterIndices[i]] = State.m->TargetParameterValues[i];
                }

                DiffData<float> rprior = pwm * (guiControls - DiffData<float>(params));
                cost.Add(std::move(rprior), 1.0f, "controls", false);
            }
            return cost;
        };

    // run solver
    Context<float> context;
    SimpleGaussNewtonSolver<float> solver;
    auto threadPool = TaskThreadPool::GlobalInstance(false);
    solver.Solve(costFunction, context, iterations, 1e-2f, 0.0f, 0.0f, threadPool.get());
    if (State.m->useSymmetry)
    {
        State.m->CurrentPose = m->symControls->SymmetricToGuiControls(v.Value());
    }
    else
    {
        State.m->CurrentPose.Set(v.Value());
    }
    DiffData<float> guiControls = State.m->CurrentPose.Evaluate();
    const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
    const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);
    m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, geometryState);
    State.m->RigMesh.SetVertices(geometryState.Vertices().Matrix());
    State.m->RigMesh.CalculateVertexNormals(true);
    Contour::UpdateContourPoints(State.m->RigMesh, State.m->Constraints);

    // set the vertex indices we need
    std::unordered_set<int> dataIndices;
    for (size_t i = 0; i < State.m->Constraints.size(); i++)
    {
        for (const auto& b : State.m->Constraints[i].BarycentricPoints)
        {
            dataIndices.insert(b.Index(0));
            dataIndices.insert(b.Index(1));
            dataIndices.insert(b.Index(2));
        }
        if (State.m->Constraints[i].type == Contour::Axis)
        {
            if (State.m->Constraints[i].vertexId[0] >= 0)
            {
                dataIndices.insert(State.m->Constraints[i].vertexId[0]);
            }
            if (State.m->Constraints[i].vertexId[1] >= 0)
            {
                dataIndices.insert(State.m->Constraints[i].vertexId[1]);
            }
        }
    }
    State.m->UsedVertexIndices.assign(dataIndices.begin(), dataIndices.end());
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
