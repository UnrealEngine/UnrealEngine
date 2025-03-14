// Copyright Epic Games, Inc. All Rights Reserved.

#include "bodyshapeeditor/BodyShapeEditor.h"
#include "bodyshapeeditor/Contour.h"
#include "bodyshapeeditor/Mixer.h"

#include <arrayview/ArrayView.h>
#include <carbon/Algorithm.h>
#include <carbon/common/Log.h>
#include <carbon/utils/ObjectPool.h>
#include <carbon/utils/StringReplace.h>
#include <carbon/utils/StringUtils.h>
#include <carbon/utils/Timer.h>
#include <terse/archives/binary/InputArchive.h>
#include <terse/archives/binary/OutputArchive.h>
#include <rig/BodyGeometry.h>
#include <rig/BodyLogic.h>
#include <rig/RBFLogic.h>
#include <rig/SymmetricControls.h>
#include <rig/SkinningWeightUtils.h>
#include <carbon/common/Defs.h>
#include <nls/Context.h>
#include <nls/Cost.h>
#include <nls/geometry/EulerAngles.h>
#include <nls/BoundedVectorVariable.h>
#include <nls/DiffData.h>
#include <nls/math/Math.h>
#include <nls/VectorVariable.h>
#include <nls/functions/LimitConstraintFunction.h>
#include <nls/functions/ProjectionConstraintFunction.h>
#include <nls/functions/AxisConstraintFunction.h>
#include <nls/functions/LengthConstraintFunction.h>
#include <nls/functions/SubtractFunction.h>
#include <nls/functions/PointPointConstraintFunction.h>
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
    Eigen::VectorXf RawControls;
    Eigen::Matrix<float, 3, -1> VertexDeltas;
    float VertexDeltaScale{1.0f};

    Eigen::VectorXf CurrentPose;
    std::vector<Mesh<float>> RigMeshes;
    std::vector<Eigen::Transform<float, 3, Eigen::Affine>> JointWorldMatrices;
    std::vector<Contour> Constraints;
    std::vector<std::vector<float>> ContourPoints;
    bool UseSymmetry = true;
    bool FineTune = false;
    bool UseMixer = true;
    float semanticWeight = 10.0f;
    Vector<float> ConstraintMeasurements;
    std::vector<std::pair<int, float>> TargetMeasurements;
    std::vector<int> TargetParameterIndices;
    std::vector<float> TargetParameterValues;
    std::vector<int> VertexPositionIndices;
    std::vector<float> VertexPositionWeights;
    std::vector<Eigen::Vector3f> VertexPositionTargets;
};

BodyShapeEditor::State::State() : m{new Private()}
{}

BodyShapeEditor::State::~State()
{
    delete m;
}

BodyShapeEditor::State::State(const State& other)
    : m(new Private(*other.m))
{}

void BodyShapeEditor::State::SetSymmetry(const bool sym) { m->UseSymmetry = sym; }
void BodyShapeEditor::State::SetFineTune(const bool tune) { m->FineTune = tune; }
bool BodyShapeEditor::State::GetSymmetric() const { return m->UseSymmetry; }
float BodyShapeEditor::State::GetSemanticWeight() {return m->semanticWeight;}
void BodyShapeEditor::State::SetSemanticWeight(float weight) {m->semanticWeight = weight;}
bool BodyShapeEditor::State::GetFineTune() const { return m->FineTune; }
void BodyShapeEditor::State::SetUseMixer(bool useMixer) { m->UseMixer = useMixer; }
bool BodyShapeEditor::State::GetUseMixer() const { return m->UseMixer; }

float BodyShapeEditor::State::VertexDeltaScale() const { return m->VertexDeltaScale; }
void BodyShapeEditor::State::SetVertexDeltaScale(float VertexDeltaScale)
{
    m->VertexDeltaScale = VertexDeltaScale;
}

const Eigen::VectorX<float>& BodyShapeEditor::State::GetPose() const
{ return m->CurrentPose; }

const Mesh<float>& BodyShapeEditor::State::GetMesh(int lod) const
{ return m->RigMeshes[static_cast<size_t>(lod)]; }

const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& BodyShapeEditor::State::GetJointWorldMatrices() const
{ return m->JointWorldMatrices; }

const Vector<float>& BodyShapeEditor::State::GetNamedConstraintMeasurements() const
{
    if (m->ConstraintMeasurements.size() == 0)
    {
        m->ConstraintMeasurements = Contour::GetContourMeasurements(m->Constraints, m->RigMeshes[0].Vertices(), m->CurrentPose);
    }
    return m->ConstraintMeasurements;
}

av::ConstArrayView<int> BodyShapeEditor::State::GetVertexPositionConstraintIndices() const
{
    if (m->VertexPositionIndices.empty())
    {
        return {};
    }
    return av::ConstArrayView<int>(m->VertexPositionIndices.data(), m->VertexPositionIndices.size());
}

av::ConstArrayView<float> BodyShapeEditor::State::GetVertexPositionConstraintTargets() const
{
    if (m->VertexPositionTargets.empty())
    {
        return {};
    }
    return av::ConstArrayView<float>(m->VertexPositionTargets[0].data(), m->VertexPositionTargets.size() * 3);
}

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
        float minY = 0.f;
        float maxY = 0.f;
        if (contour.vertexId[0] == -1)
        {
            minY = m->RigMeshes[0].Vertices().row(1).minCoeff();
        }
        else
        {
            int minVertexIndex = contour.vertexId[0];
            minY = m->RigMeshes[0].Vertices().row(1)[minVertexIndex];
        }

        if (contour.vertexId[1] == -1)
        {
            maxY = m->RigMeshes[0].Vertices().row(1).maxCoeff();
        }
        else
        {
            int maxVertexIndex = contour.vertexId[1];
            maxY = m->RigMeshes[0].Vertices().row(1)[maxVertexIndex];
        }

        contour.ContourPoints[1] = minY;
        contour.ContourPoints[4] = maxY;
    }
    else
    {
        contour.ContourPoints.resize(contour.BarycentricPoints.size() * 3);
        for (size_t j = 0; j < contour.BarycentricPoints.size(); j++)
        {
            const auto Vertex = contour.BarycentricPoints[j].Evaluate<3>(m->RigMeshes[0].Vertices());
            contour.ContourPoints[j * 3 + 0] = Vertex[0];
            contour.ContourPoints[j * 3 + 1] = Vertex[1];
            contour.ContourPoints[j * 3 + 2] = Vertex[2];
        }
    }
    return contour.ContourPoints;
}

void BodyShapeEditor::State::Reset()
{
    m->CurrentPose.setZero();
    m->TargetMeasurements.clear();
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

void BodyShapeEditor::State::SetVertexPositionConstraint(int VertexIndex, float X, float Y, float Z, float Weight)
{
    // check if constraint already exists
    size_t index = 0;
    for (index = 0; index < m->VertexPositionIndices.size(); index++)
    {
        if (m->VertexPositionIndices[index] == VertexIndex)
        {
            break;
        }
    }

    if (index == m->VertexPositionIndices.size())
    {
        m->VertexPositionIndices.push_back(VertexIndex);
        m->VertexPositionTargets.push_back(Eigen::Vector3f(X, Y, Z));
        m->VertexPositionWeights.push_back(Weight);
    }
    else
    {
        m->VertexPositionTargets[index] = Eigen::Vector3f(X, Y, Z);
        m->VertexPositionWeights[index] = Weight;
    }
}

void BodyShapeEditor::State::RemoveVertexPositionConstraint(int VertexIndex)
{
    // check if constraint already exists
    size_t index = 0;
    for (index = 0; index < m->VertexPositionIndices.size(); index++)
    {
        if (m->VertexPositionIndices[index] == VertexIndex)
        {
            break;
        }
    }

    if (index < m->VertexPositionIndices.size())
    {
        m->VertexPositionIndices.erase(m->VertexPositionIndices.begin() + index);
        m->VertexPositionWeights.erase(m->VertexPositionWeights.begin() + index);
        m->VertexPositionTargets.erase(m->VertexPositionTargets.begin() + index);
    }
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
    std::shared_ptr<BodyGeometry<float>> combinedBodyArchetypeRigGeometry;
    std::vector<int> fineTuneParameters;
    std::vector<int> fineTuneParametersSymmetric;
    std::vector<Contour> Constraints;
    std::vector<int> localIndices;
    std::vector<int> globalIndices;
    std::vector<int> poseIndices;
    std::vector<std::vector<int>> bodyToCombinedMapping;
    std::vector<std::map<int, int>> combinedToBodyMapping;
    std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData;
    std::vector<Eigen::Matrix<int, 3, -1>> meshTriangles;
    SparseMatrix<float> gwm;
    std::map<std::string, std::pair<int, int>> helperJointMap;
    ObjectPool<BodyGeometry<float>::State> StatePool;
    ObjectPool<BodyGeometry<float>::State> StatePoolJacobian;
    mutable std::vector<Eigen::Matrix3Xf> meshVertices;
    mutable std::unique_ptr<AABBTree<float>> aabbTree;
    std::shared_ptr<TaskThreadPool> threadPool;
    std::shared_ptr<Mixer<float>> mixer;

    //! region names
    std::vector<std::string> regionNames;
    //! map of skeleton pca region to raw controls
    std::map<std::string, std::vector<int>> skeletonPcaControls;
    //! map of shape pca region to raw controls
    std::map<std::string, std::vector<int>> shapePcaControls;
    //! symmetric mapping of pca regions
    std::map<std::string, std::string> symmetricPartMapping;
    //! mapping from raw to gui controls
    std::vector<int> rawToGuiControls;
    //! mapping from gui to raw controls
    std::vector<int> guiToRawControls;
    //! linear matrix mapping gui to raw controls: rawControls = guiToRawMapping * guiControls
    Eigen::MatrixX<float> guiToRawMappingMatrix;
    //! matrix to solve from raw to global gui controls
    Eigen::MatrixX<float> rawToGlobalGuiControlsSolveMatrix;
    //! vertex mask for each pca part
    std::map<std::string, VertexWeights<float>> partWeights;
    //! identity evaluation matrix from raw controls
    Eigen::MatrixX<float> identityEvaluationMatrix;

    void CalculateCombinedLods(BodyShapeEditor::State& state) const;
    std::vector<int> maxSkinWeights = { 12, 8, 4, 4 };
    std::vector<std::map<std::string, std::map<std::string, float>>> jointSkinningWeightLodPropagationMap;
};

BodyShapeEditor::~BodyShapeEditor()
{
    delete m;
}

BodyShapeEditor::BodyShapeEditor() : m{new Private()}
{}


const std::vector<int>& BodyShapeEditor::GetMaxSkinWeights() const
{
    return m->maxSkinWeights;
}

void BodyShapeEditor::SetMaxSkinWeights(const std::vector<int>& maxSkinWeights) { m->maxSkinWeights = maxSkinWeights; }


void BodyShapeEditor::SetThreadPool(const std::shared_ptr<TaskThreadPool>& threadPool) { m->threadPool = threadPool; }

void BodyShapeEditor::Private::CalculateCombinedLods(BodyShapeEditor::State& state) const
{
    if (combinedLodGenerationData)
    {
        std::map<std::string, Eigen::Matrix<float, 3, -1>> lod0Vertices, higherLodVertices;
        const auto baseMeshes = combinedLodGenerationData->Lod0MeshNames();
        if (baseMeshes.size() != 1)
        {
            CARBON_CRITICAL("There should be 1 lod 0 mesh for the combined body model");
        }
        lod0Vertices[baseMeshes[0]] = state.m->RigMeshes[0].Vertices();

        bool bCalculatedLods = combinedLodGenerationData->Apply(lod0Vertices, higherLodVertices);
        if (!bCalculatedLods)
        {
            CARBON_CRITICAL("Failed to generate lods for the combined body model");
        }
        for (const auto& lodVertices : higherLodVertices)
        {
            int lod = combinedLodGenerationData->LodForMesh(lodVertices.first);
            state.m->RigMeshes[static_cast<size_t>(lod)].SetVertices(lodVertices.second);
            state.m->RigMeshes[static_cast<size_t>(lod)].CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/ true);
        }
    }
}

std::shared_ptr<BodyShapeEditor::State> BodyShapeEditor::CreateState() const
{
    auto state = std::shared_ptr<State>(new State());
    state->m->CurrentPose = Eigen::VectorX<float>::Zero(m->rigLogic->NumGUIControls());
    state->m->Constraints = m->Constraints;
    UpdateState(*state);

    return state;
}

void BodyShapeEditor::UpdateState(State& State, const Eigen::VectorXf& Pose) const
{
    if (Pose.size() != State.m->CurrentPose.size())
    {
        CARBON_CRITICAL("pose has incorrect size: expected {}, but got {}", State.m->CurrentPose.size(), Pose.size());
    }
    State.m->CurrentPose = Pose;
    UpdateState(State);
}

void BodyShapeEditor::UpdateState(State& State) const
{
    State.m->RawControls = m->rigLogic->EvaluateRawControls(State.m->CurrentPose).Value();
    if (m->mixer && State.m->UseMixer)
    {
        State.m->VertexDeltas = m->mixer->EvaluateDelta(m->mixer->GetWeights(State.m->RawControls));
    }
    else
    {
        // clear vertex deltas
        State.m->VertexDeltas.resize(3, 0);
    }
    EvaluateState(State);
}

void BodyShapeEditor::EvaluateState(State& State) const
{
    BodyGeometry<float>::State geometryState;
    const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, State.m->RawControls);
    if (State.m->VertexDeltas.size() > 0)
    {
        m->rigGeometry->EvaluateBodyGeometryWithOffset(0, State.m->VertexDeltaScale * State.m->VertexDeltas, joints, State.m->RawControls, geometryState);
    }
    else
    {
        m->rigGeometry->EvaluateBodyGeometry(0, joints, State.m->RawControls, geometryState);
    }
    Eigen::Matrix3Xf verts = geometryState.Vertices().Matrix();
    float floorOffset = verts.row(1).minCoeff();
    verts.row(1).array() -= floorOffset;

    State.m->RigMeshes.resize(m->meshTriangles.size());

    for (size_t i = 0; i < m->meshTriangles.size(); ++i)
    {
        if (State.m->RigMeshes[i].NumTriangles() != (int)m->meshTriangles[i].cols())
        {
            State.m->RigMeshes[i].SetTriangles(m->meshTriangles[i]);
        }
    }

    const auto& jointWMs = geometryState.GetWorldMatrices();
    State.m->JointWorldMatrices = jointWMs;

    Eigen::Vector3f offsetTranslation(0.0f, floorOffset, 0.0f);
    for (int i = 1; i < jointWMs.size(); i++)
    {
        State.m->JointWorldMatrices[i].translate(offsetTranslation);
    }


    State.m->RigMeshes[0].SetVertices(std::move(verts));
    State.m->RigMeshes[0].CalculateVertexNormals(true, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/ true);

    m->CalculateCombinedLods(State);
    UpdateHelperJoints(geometryState.Vertices().Matrix(), State.m->JointWorldMatrices);
        UpdateContourPoints(State);
    State.m->ConstraintMeasurements = Contour::GetContourMeasurements(State.m->Constraints, State.m->RigMeshes[0].Vertices(), State.m->RawControls);
}

void BodyShapeEditor::UpdateGuiFromRawControls(State& state) const
{
    const Eigen::VectorXf prevRawControls = state.m->RawControls;

    state.m->CurrentPose = Eigen::VectorXf::Zero(state.m->CurrentPose.size());
    state.m->CurrentPose(m->globalIndices) = m->rawToGlobalGuiControlsSolveMatrix * prevRawControls;
    Eigen::VectorXf newRawControls = m->rigLogic->EvaluateRawControls(state.m->CurrentPose).Value();
    for (int vID = 0; vID < (int)m->rawToGuiControls.size(); ++vID)
    {
        const int guiID = m->rawToGuiControls[vID];
        if (guiID >= 0)
        {
            state.m->CurrentPose[guiID] += prevRawControls[vID] - newRawControls[vID];
        }
    }
}

int BodyShapeEditor::NumLODs() const
{
    if (!m->combinedLodGenerationData)
    {
        return 1;
    }
    else
    {
        return static_cast<int>(m->combinedLodGenerationData->HigherLodMeshNames().size()) + 1;
    }
}

Eigen::VectorXf BodyShapeEditor::SolveForTemplateMesh(const Mesh<float>& TargetMesh, const FitToTargetOptions& fitToTargetOptions)
{
    std::vector<int> localRawControls;
    for (int guiID : m->localIndices)
    {
        int rawID = m->guiToRawControls[guiID];
        if (rawID >= 0)
        {
            localRawControls.push_back(rawID);
        }
    }
    std::shared_ptr<BodyGeometry<float>::State> geometryState = m->StatePoolJacobian.Aquire();
    
    if (m->identityEvaluationMatrix.size() == 0)
    {
        Eigen::MatrixXf evaluationMatrix = Eigen::MatrixXf::Zero(m->rigGeometry->GetMesh(0).NumVertices() * 3, (int)localRawControls.size());
        {
            Eigen::VectorXf zeroRawControls = Eigen::VectorXf::Zero(m->rigLogic->NumRawControls());
            DiffData<float> zeroJoints = m->rigLogic->EvaluateJoints(0, zeroRawControls);
            m->rigGeometry->EvaluateBodyGeometry(0, zeroJoints, zeroRawControls, *geometryState);
            Eigen::Matrix3Xf zeroVertices = geometryState->Vertices().Matrix();
            
            for (int i = 0; i < (int)localRawControls.size(); ++i)
            {
                Eigen::VectorXf rawControls = Eigen::VectorXf::Zero(m->rigLogic->NumRawControls());
                rawControls[localRawControls[i]] = 1.0f;
                DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);
                m->rigGeometry->EvaluateBodyGeometry(0, joints, rawControls, *geometryState);
                Eigen::Matrix3Xf newVertices = geometryState->Vertices().Matrix();
                evaluationMatrix.col(i) = (newVertices - zeroVertices).reshaped();
            }
        }
        m->identityEvaluationMatrix = evaluationMatrix;
    }

    Eigen::VectorXf newRawControls = Eigen::VectorXf::Zero(m->rigLogic->NumRawControls());

    if (fitToTargetOptions.optimizeEdges)
    {
        // fit edges
        const std::vector<std::pair<int, int>> edges = m->rigGeometry->GetMesh(0).GetEdges({});
        std::vector<Eigen::Triplet<float>> triplets;
        for (int i = 0; i < (int)edges.size(); ++i)
        {
            for (int k = 0; k < 3; ++k)
            {
                triplets.push_back(Eigen::Triplet<float>(3 * i + k, 3 * edges[i].first + k, 1.0f));
                triplets.push_back(Eigen::Triplet<float>(3 * i + k, 3 * edges[i].second + k, -1.0f));
            }
        }
        Eigen::SparseMatrix<float> edgeMatrix(3 * edges.size(), m->identityEvaluationMatrix.rows());
        edgeMatrix.setFromTriplets(triplets.begin(), triplets.end());
        const Eigen::MatrixXf A = edgeMatrix * m->identityEvaluationMatrix;
        const Eigen::VectorXf Atb = A.transpose() * edgeMatrix * (TargetMesh.Vertices() - m->rigGeometry->GetMesh(0).Vertices()).reshaped();

        Eigen::MatrixXf AtA = A.transpose() * A;
        if (fitToTargetOptions.regularization > 0)
        {
            AtA += Eigen::VectorXf::Constant(AtA.cols(), fitToTargetOptions.regularization).asDiagonal();
        }
        
        newRawControls = AtA.template selfadjointView<Eigen::Lower>().llt().solve(Atb);
    }
    else
    {
        // fit vertices
        const Eigen::MatrixXf& A = m->identityEvaluationMatrix;
        const Eigen::VectorXf Atb = A.transpose() * (TargetMesh.Vertices() - m->rigGeometry->GetMesh(0).Vertices()).reshaped();
        Eigen::MatrixXf AtA = A.transpose() * A;
        if (fitToTargetOptions.regularization > 0)
        {
            AtA += Eigen::VectorXf::Constant(AtA.cols(), fitToTargetOptions.regularization).asDiagonal();
        }
        newRawControls = AtA.template selfadjointView<Eigen::Lower>().llt().solve(Atb);
    }

    return newRawControls;
}

Eigen::VectorXf BodyShapeEditor::SolveForTemplateMesh(ConstArrayView<int> indices_,
                                                            const Eigen::Matrix<float, 3, -1>& targets,
                                                            float regularization,
                                                            int iterations)
{
    const Eigen::VectorXi targetIndices { Eigen::Map<const Eigen::VectorXi>{ indices_.data(), static_cast<Eigen::Index>(indices_.size()) } };
    std::shared_ptr<BodyGeometry<float>::State> geometryState = m->StatePoolJacobian.Aquire();
    std::vector<int> indices{ indices_.data(), indices_.data() + indices_.size() };
    Eigen::VectorXf m_targetWeights = Eigen::VectorXf::Ones(indices.size());
    VectorVariable<float> v{ m->rigLogic->NumGUIControls() };
    v.SetZero();

    // define cost function
    std::function<Cost<float>(Context<float>*)> costFunction = [&](Context<float>* context) {
            Cost<float> cost;

            // evaluate mesh
            DiffData<float> guiControls = v.Evaluate(context);


            const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
            DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);
            m->rigGeometry->EvaluateIndexedBodyGeometry(0, joints, rawControls, indices, *geometryState);

            cost.Add(PointPointConstraintFunction<float, 3>::Evaluate(
                         geometryState->Vertices(),
                         targetIndices,
                         targets,
                         m_targetWeights,
                         1e-4f * 1.0f), 1.0f, "Keypoints");
            cost.Add(m->gwm * guiControls, regularization, "", false);
            return cost;
        };
    Context<float> context;
    SimpleGaussNewtonSolver<float> solver;
    solver.Solve(costFunction,
                 context,
                 iterations,
                 0.0f,
                 1e-4f,
                 0.0f,
                 TaskThreadPool::GlobalInstance(true).get());
    return v.Value();
}

void BodyShapeEditor::Init(std::shared_ptr<BodyLogic<float>> bodyLogic,
                           std::shared_ptr<BodyGeometry<float>> combinedBodyArchetypeGeometry,
                           std::shared_ptr<BodyGeometry<float>> bodyGeometry,
                           av::ConstArrayView<Contour> contours,
                           const std::vector<std::map<std::string,
                                                      std::map<std::string, float>>>& jointSkinningWeightLodPropagationMap,
                           const std::vector<int>& maxSkinWeightsPerVertexForEachLod,
                           std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData,
                           const std::map<std::string, std::pair<int, int>>& helperJointMap,
                           const std::map<std::string, VertexWeights<float>>& partWeights)
{
    m->rigLogic = bodyLogic;
    m->rigGeometry = bodyGeometry;
    m->combinedBodyArchetypeRigGeometry = combinedBodyArchetypeGeometry;
    m->helperJointMap = helperJointMap;
    m->combinedLodGenerationData = combinedLodGenerationData;
    m->partWeights = partWeights;

    m->rigGeometry->SetThreadPool(m->threadPool);

    m->Constraints.assign(contours.begin(), contours.end());
    m->localIndices.clear();
    m->globalIndices.clear();
    m->poseIndices.clear();
    const std::vector<std::string>& controlNames = m->rigLogic->GuiControlNames();

    for (int i = 0; i < int(controlNames.size()); ++i)
    {
        // LOG_INFO("control {}: {}", i, controlNames[i]);
        const std::string& name = controlNames[i];
        if (name.find("global_") != name.npos)
        {
            m->globalIndices.emplace_back(i);
        }
        else if (name.find("local_") != name.npos)
        {
            m->localIndices.emplace_back(i);
        }
        else if (name.find("pose_") != name.npos)
        {
            m->poseIndices.emplace_back(i);
        }
        else
        {
            CARBON_CRITICAL("unknown control \"{}\"", name);
        }
    }

    const std::vector<std::string>& guiControlNames = m->rigLogic->GuiControlNames();
    const std::vector<std::string>& rawControlNames = m->rigLogic->RawControlNames();
    std::map<std::string, std::vector<int>> skeletonPcaControls;
    std::map<std::string, std::vector<int>> shapePcaControls;
    std::map<std::string, std::string> symmetricPartMapping;
    std::set<std::string> regionNamesSet;
    for (int i = 0; i < int(rawControlNames.size()); ++i)
    {
        std::string name = rawControlNames[i];
        size_t suffixPos = name.find_last_of('_');
        if (suffixPos != std::string::npos)
        {
            name = name.substr(0, suffixPos);
        }
        const bool isLeft = StringEndsWith(name, "_l");
        const bool isRight = StringEndsWith(name, "_r");
        //const bool isCenter = !isLeft && !isRight;
        const bool isPose = StringStartsWith(name, "pose");
        std::string partname = name;
        if (StringStartsWith(name, "local_joint_"))
        {
            // skeleton pca
            partname = ReplaceSubstring(partname, "local_joint_", "");
            skeletonPcaControls[partname].push_back(i);
        }
        else if (StringStartsWith(name, "local_"))
        {
            // shape pca
            partname = ReplaceSubstring(partname, "local_", "");
            shapePcaControls[partname].push_back(i);
        }
        else if (!isPose)
        {
            LOG_ERROR("unknown control {}", rawControlNames[i]);
        }

        if (!isPose)
        {
            if (isLeft) symmetricPartMapping[partname] = partname.substr(0, partname.size() -2) + "_r";
            else if (isRight) symmetricPartMapping[partname] = partname.substr(0, partname.size() -2) + "_l";
            else symmetricPartMapping[partname] = partname;
            regionNamesSet.insert(partname);
        }
    }
    m->skeletonPcaControls = skeletonPcaControls;
    m->shapePcaControls = shapePcaControls;
    m->symmetricPartMapping = symmetricPartMapping;
    m->regionNames = std::vector<std::string>(regionNamesSet.begin(), regionNamesSet.end());

    m->rawToGuiControls = std::vector<int>(rawControlNames.size(), -1);
    m->guiToRawControls = std::vector<int>(guiControlNames.size(), -1);
    for (int i = 0; i < (int)rawControlNames.size(); ++i)
    {
        m->rawToGuiControls[i] = GetItemIndex<std::string>(m->rigLogic->GuiControlNames(), rawControlNames[i]);
    }
    for (int i = 0; i < (int)guiControlNames.size(); ++i)
    {
        m->guiToRawControls[i] = GetItemIndex<std::string>(m->rigLogic->RawControlNames(), guiControlNames[i]);
    }

    m->guiToRawMappingMatrix = Eigen::MatrixX<float>::Zero(m->rigLogic->NumRawControls(), m->rigLogic->NumGUIControls());
    for (int i = 0; i < m->rigLogic->NumGUIControls(); ++i)
    {
        Eigen::VectorX<float> guiControls = Eigen::VectorX<float>::Zero(m->rigLogic->NumGUIControls());
        Eigen::VectorX<float> value0 = m->rigLogic->EvaluateRawControls(guiControls).Value();
        guiControls[i] = 1.0f;
        Eigen::VectorX<float> value1 = m->rigLogic->EvaluateRawControls(guiControls).Value();
        m->guiToRawMappingMatrix.col(i) = value1 - value0;
    }
    {
        auto A = m->guiToRawMappingMatrix(Eigen::all, m->globalIndices);
        m->rawToGlobalGuiControlsSolveMatrix = (A.transpose() * A).inverse() * A.transpose();
    }

    m->meshTriangles.resize(NumLODs());
    m->meshVertices.resize(NumLODs());
    // get lod 0 from the pca model rig geometry, as we will always have this (combinedBodyArchetypeRigGeometry is optional)
    Mesh<float> triMesh = m->rigGeometry->GetMesh(0);
    triMesh.Triangulate();
    m->meshTriangles[0] = triMesh.Triangles();
    m->meshVertices[0] = triMesh.Vertices();

    if (m->combinedBodyArchetypeRigGeometry)
    {
        for (size_t i = 1; i < static_cast<size_t>(NumLODs()); ++i)
        {
            triMesh = m->combinedBodyArchetypeRigGeometry->GetMesh(static_cast<int>(i));
            triMesh.Triangulate();

            m->meshTriangles[i] = triMesh.Triangles();
            m->meshVertices[i] = triMesh.Vertices();
        }
    }

    m->aabbTree = std::make_unique<AABBTree<float>>(m->meshVertices[0].transpose(), m->meshTriangles[0].transpose());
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

    // set controls for finetuning
    m->fineTuneParameters.clear();
    for (int i = 0; i < m->rigLogic->NumGUIControls(); i++)
    {
        const std::string& nm = m->rigLogic->GuiControlNames()[i];
        if ((nm.substr(0, 5) != "local") || (nm.find("_joint_") != std::string::npos))
        {
            m->fineTuneParameters.push_back(i);
        }
    }
    m->fineTuneParametersSymmetric.clear();
    for (int i = 0; i < m->symControls->NumSolveControls(); i++)
    {
        const std::string& nm = m->symControls->GetControlNames()[i];
        if ((nm.substr(0, 5) != "local") || (nm.find("_joint_") != std::string::npos))
        {
            m->fineTuneParametersSymmetric.push_back(i);
        }
    }

    m->maxSkinWeights = maxSkinWeightsPerVertexForEachLod;

    m->jointSkinningWeightLodPropagationMap = jointSkinningWeightLodPropagationMap;
}

std::vector<std::vector<int>> ReadBodyToCombinedMapping(const JsonElement& json)
{
    std::vector<std::vector<int>> mappings {};

    if (!json.Contains("body_to_combined"))
    {
        CARBON_CRITICAL("Invalid json file. Missing \"body_to_combined\" mapping.");
    }

    const std::uint16_t LODCount = 4u;

    if (json["body_to_combined"].Size() == LODCount)
    {
        mappings = json["body_to_combined"].Get<std::vector<std::vector<int>>>();
    }
    else
    {
        mappings.push_back(json["body_to_combined"].Get<std::vector<int>>());
        mappings.resize(LODCount);
    }
    return mappings;
}

std::vector<std::vector<int>> ReadBodyToCombinedMapping(const std::string& jsonString)
{
    const JsonElement json = ReadJson(jsonString);
    return ReadBodyToCombinedMapping(json);
}

void BodyShapeEditor::Init(const dna::Reader* reader,
                           dna::Reader* InCombinedArchetypeBodyDnaReader,
                           const std::vector<std::map<std::string,
                                                      std::map<std::string,
                                                               float>>>& JointSkinningWeightLodPropagationMap,
                           const std::vector<int>& maxSkinWeightsPerVertexForEachLod,
                           std::shared_ptr<const LodGeneration<float>> combinedLodGenerationData)
{
    auto rigLogic = std::make_shared<BodyLogic<float>>();
    auto rigGeometry = std::make_shared<BodyGeometry<float>>(m->threadPool);
    std::shared_ptr<BodyGeometry<float>> combinedArchetypeRigGeometry = nullptr;

    if (!rigLogic->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }
    if (!rigGeometry->Init(reader))
    {
        CARBON_CRITICAL("failed to decode rig");
    }
    if (InCombinedArchetypeBodyDnaReader)
    {
        combinedArchetypeRigGeometry = std::make_shared<BodyGeometry<float>>(m->threadPool);
        if (!combinedArchetypeRigGeometry->Init(InCombinedArchetypeBodyDnaReader))
        {
            CARBON_CRITICAL("failed to decode body archetype");
        }
    }

    const auto pcaJsonStringView = reader->getMetaDataValue("pca_model");
    const JsonElement pcaModelJson = ReadJson(std::string { pcaJsonStringView.data(), pcaJsonStringView.size() });
    const std::vector<Contour> contours = Contour::FromJSON(pcaModelJson);
    const auto mixerJsonStringView = reader->getMetaDataValue("mixer_model");
    if (mixerJsonStringView.size() > 0u)
    {
        m->mixer = std::make_shared<Mixer<float>>(reader);
    }
    std::map<std::string, std::pair<int, int>> helperJointMap;
    if (pcaModelJson.Contains("joint_correspondence"))
    {
        for (const auto& element : pcaModelJson["joint_correspondence"].Array())
        {
            const std::string jointName = element["joint_name"].String();
            const int jointIndex = rigGeometry->GetJointIndex(jointName);
            helperJointMap[jointName] = std::pair<int, int>(jointIndex, element["vID"].Get<int>());
        }
    }

    std::map<std::string, VertexWeights<float>> partWeights;
    if (pcaModelJson.Contains("part_weights"))
    {
        partWeights = VertexWeights<float>::LoadAllVertexWeights(pcaModelJson["part_weights"], rigGeometry->GetMesh(0).NumVertices());
    }

    Init(rigLogic, combinedArchetypeRigGeometry, rigGeometry, contours, JointSkinningWeightLodPropagationMap, maxSkinWeightsPerVertexForEachLod, combinedLodGenerationData, helperJointMap, partWeights);

    m->bodyToCombinedMapping = ReadBodyToCombinedMapping(pcaModelJson);

    // create the reverse mapping
    m->combinedToBodyMapping = std::vector<std::map<int, int>>(m->bodyToCombinedMapping.size());
    for (size_t lod = 0; lod < m->bodyToCombinedMapping.size(); ++lod)
    {
        for (size_t i = 0; i < m->bodyToCombinedMapping[lod].size(); ++i)
        {
            const int combinedIndex = m->bodyToCombinedMapping[lod][i];
            m->combinedToBodyMapping[lod][combinedIndex] = int(i);
        }
    }
}

void BodyShapeEditor::SetBodyToCombinedMapping(int lod, av::ConstArrayView<int> bodyToCombinedMapping)
{
    if (lod >= m->bodyToCombinedMapping.size())
    {
        m->bodyToCombinedMapping.resize(lod + 1u);
    }
    m->bodyToCombinedMapping[lod].assign(bodyToCombinedMapping.begin(),
                                         bodyToCombinedMapping.end());
}

av::ConstArrayView<int> BodyShapeEditor::GetBodyToCombinedMapping(int lod) const
{
    return m->bodyToCombinedMapping[lod];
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
    for (size_t i = 0; i < Constraints.size(); i++)
    {
        if (Constraints[i].type == Contour::type_t::Semantic)
        {
            minVals[i] *= 1.5f;
            maxVals[i] *= 1.5f;
        }
    }
    std::copy_n(minVals.data(), minVals.size(), MinValues.data());
    std::copy_n(maxVals.data(), maxVals.size(), MaxValues.data());
}

std::shared_ptr<BodyShapeEditor::State> BodyShapeEditor::RestoreState(trio::BoundedIOStream* InputStream)
{
    auto state = std::shared_ptr<State>(new State());
    terse::BinaryInputArchive<trio::BoundedIOStream> archive{ InputStream };
    std::vector<float> tempValues;
    archive(tempValues);
    state->m->CurrentPose = Eigen::Map<const Eigen::VectorX<float>>{ tempValues.data(), static_cast<Vector<float>::Index>(tempValues.size()) };
    archive(state->m->TargetMeasurements);
    state->m->Constraints = m->Constraints;

    UpdateState(*state);
    return state;
}

void BodyShapeEditor::DumpState(const State& state, trio::BoundedIOStream* OutputStream)
{
    terse::BinaryOutputArchive<trio::BoundedIOStream> archive{ OutputStream };
    const auto& CurrentPose = state.m->CurrentPose;
    archive(std::vector<float> { CurrentPose.data(), CurrentPose.data() + static_cast<std::size_t>(CurrentPose.size()) });
    archive(state.m->TargetMeasurements);
}

void BodyShapeEditor::Solve(State& State, float priorWeight, const int iterations) const
{
    std::shared_ptr<BodyGeometry<float>::State> geometryState = m->StatePoolJacobian.Aquire();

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
    std::vector<int> indices;

    {
        std::vector<bool> used(m->rigGeometry->GetMesh(0).NumVertices(), false);
        for (size_t i = 0; i < State.m->Constraints.size(); i++)
        {
            for (const auto& b : State.m->Constraints[i].BarycentricPoints)
            {
                used[b.Index(0)] = true;
                used[b.Index(1)] = true;
                used[b.Index(2)] = true;
            }
            if (State.m->Constraints[i].type == Contour::Axis)
            {
                if (State.m->Constraints[i].vertexId[0] >= 0)
                {
                    used[State.m->Constraints[i].vertexId[0]] = true;
                }
                if (State.m->Constraints[i].vertexId[1] >= 0)
                {
                    used[State.m->Constraints[i].vertexId[1]] = true;
                }
            }
        }
        for (int vID = 0; vID < (int)used.size(); ++vID)
        {
            if (used[vID])
            {
                indices.push_back(vID);
            }
        }
    }

    // find lowest and highest vertex along Y axis
    int minYIndex;
    int maxYIndex;
    m->rigGeometry->GetMesh(0).Vertices().row(1).minCoeff(&minYIndex);
    m->rigGeometry->GetMesh(0).Vertices().row(1).maxCoeff(&maxYIndex);

    indices.push_back(minYIndex);
    indices.push_back(maxYIndex);

    VectorVariable<float> v{ 0 };

    if (State.m->UseSymmetry)
    {
        v = VectorVariable<float>(m->symControls->NumSolveControls());
        v.Set(m->symControls->GuiToSymmetricControls(State.m->CurrentPose));
        if (State.m->FineTune)
        {
            v.MakeIndividualIndicesConstant(m->fineTuneParametersSymmetric);
        }
    }
    else
    {
        v = VectorVariable<float>(State.m->CurrentPose.size());
        v.Set(State.m->CurrentPose);
        if (State.m->FineTune)
        {
            v.MakeIndividualIndicesConstant(m->fineTuneParameters);
        }
    }

    // define cost function
    std::function<Cost<float>(Context<float>*)> costFunction = [&](Context<float>* context) {
            Cost<float> cost;
            DiffData<float> guiControls = v.Evaluate(context);
            if (State.m->UseSymmetry)
            {
                guiControls = m->symControls->EvaluateSymmetricControls(guiControls);
            }
            const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
            const DiffData<float> joints = m->rigLogic->EvaluateJoints(0, rawControls);

            // add limit constraints
            cost.Add(LimitConstraintFunction<float>::Evaluate(guiControls, *m->rigLogic, 0.05f), 1.0f, "Limit");
            m->rigGeometry->EvaluateIndexedBodyGeometry(0, joints, rawControls, indices, *geometryState);
            const DiffDataMatrix<float, 3, -1>& vertices = geometryState->Vertices();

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
                int highPoint = maxYIndex;
                int lowPoint = minYIndex;
                if (State.m->Constraints[index].vertexId[0] != -1)
                {
                    lowPoint = State.m->Constraints[index].vertexId[0];
                }
                if (State.m->Constraints[index].vertexId[1] != -1)
                {
                    highPoint = State.m->Constraints[index].vertexId[1];
                }
                DiffData<float> axis = AxisConstraintFunction<float>::Evaluate(vertices, 1, lowPoint, highPoint, targetLength, 1.0f);
                cost.Add(std::move(axis), 1.0f, "Axis", false);
            }

            {
                
                DiffData<float> projectionTerm = ProjectionConstraintFunction<float>::Evaluate(rawControls,
                                                                                               usedSemanticWeights,
                                                                                               targetSemantic,
                                                                                               1.0f);
                cost.Add(std::move(projectionTerm), State.m->semanticWeight, "semantic", false);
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
    if (State.m->UseSymmetry)
    {
        State.m->CurrentPose = m->symControls->SymmetricToGuiControls(v.Value());
    }
    else
    {
        State.m->CurrentPose = v.Value();
    }

    State.m->RawControls = m->rigLogic->EvaluateRawControls(DiffData<float>(State.m->CurrentPose)).Value();
    UpdateGuiFromRawControls(State);
    UpdateState(State);
}

void BodyShapeEditor::UpdateHelperJoints(const Eigen::Matrix<float, 3, -1>& vertices,
                                         std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& worldMatrices) const
{
    for (const auto& [jointName, jointId_vID] : m->helperJointMap)
    {
        worldMatrices[jointId_vID.first].translation() = vertices.col(jointId_vID.second);
    }
}

void BodyShapeEditor::UpdateContourPoints(State& State) const
{
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);

    if ((int)State.m->RigMeshes[0].Vertices().size() != m->meshVertices[0].size())
    {
        CARBON_CRITICAL("Invalid size!");
    }
    m->meshVertices[0] = State.m->RigMeshes[0].Vertices();
    m->aabbTree->Update(m->threadPool.get());

    Contour::UpdateContourPoints(State.m->Constraints,
                                 m->meshVertices[0],
                                 State.m->RigMeshes[0].VertexNormals(),
                                 m->meshTriangles[0],
                                 *m->aabbTree,
                                 m->threadPool.get());
}

void BodyShapeEditor::StateToDna(const State& State, dna::Writer* InOutDnaWriter) const
{
    // Set geometry
    if (m->mixer)
    {
        std::vector<SparseMatrix<float>> vertexInfluenceWeights;
        GetVertexInfluenceWeights(State, vertexInfluenceWeights);

        // update the skinning weights in the DNA
        for (int lod = 0; lod < NumLODs(); ++lod)
        {
            int numVertices = static_cast<int>(vertexInfluenceWeights[size_t(lod)].rows());
            // map weights from combined to headless body
            for (int vID = numVertices - 1; vID >= 0; --vID)
            {
                if (m->combinedToBodyMapping[lod].find(vID) != m->combinedToBodyMapping[lod].end())
                {
                    int bodyVID = m->combinedToBodyMapping[lod][vID];
                    std::vector<float> weights;
                    std::vector<uint16_t> indices;

                    for (typename SparseMatrix<float>::InnerIterator it(vertexInfluenceWeights[size_t(lod)], vID); it; ++it)
                    {
                        if (it.value() != float(0))
                        {
                            weights.push_back(it.value());
                            indices.emplace_back((uint16_t)it.col());
                        }
                    }

                    InOutDnaWriter->setSkinWeightsValues(lod, bodyVID, weights.data(), (uint16_t)weights.size());
                    InOutDnaWriter->setSkinWeightsJointIndices(lod, bodyVID, indices.data(), (uint16_t)indices.size());
                }
            }
        }
    }


    for (int lod = 0; lod < NumLODs(); ++lod)
    {
        const av::ConstArrayView<int> bodyToCombinedMapping = GetBodyToCombinedMapping(static_cast<int>(lod));
        int numBodyVertices = static_cast<int>(bodyToCombinedMapping.size());
		const auto& combinedVertices = State.GetMesh(lod).Vertices();
		const auto& combinedVertexNormals = State.GetMesh(lod).VertexNormals();
		std::vector<dna::Position> bodyVertexPositions;
		bodyVertexPositions.reserve(numBodyVertices);
		std::vector<dna::Position> bodyVertexNormals;
		bodyVertexNormals.reserve(numBodyVertices);
		uint16_t meshIndex = static_cast<uint16_t>(lod);

        for (size_t bodyVertexIndex = 0; bodyVertexIndex < bodyToCombinedMapping.size(); bodyVertexIndex++)
        {
            int combinedVertextIndex = bodyToCombinedMapping[bodyVertexIndex];

            dna::Position bodyVertexPosition;

            bodyVertexPosition.x = combinedVertices.col(combinedVertextIndex)[0];
            bodyVertexPosition.y = combinedVertices.col(combinedVertextIndex)[1];
            bodyVertexPosition.z = combinedVertices.col(combinedVertextIndex)[2];

            bodyVertexPositions.push_back(bodyVertexPosition);


			dna::Position bodyVertexNormal;

			bodyVertexNormal.x = combinedVertexNormals.col(combinedVertextIndex)[0];
			bodyVertexNormal.y = combinedVertexNormals.col(combinedVertextIndex)[1];
			bodyVertexNormal.z = combinedVertexNormals.col(combinedVertextIndex)[2];

			bodyVertexNormals.push_back(bodyVertexNormal);

        }
		InOutDnaWriter->setVertexPositions(meshIndex, bodyVertexPositions.data(), uint32_t(bodyVertexPositions.size()));
		InOutDnaWriter->setVertexNormals(meshIndex, bodyVertexNormals.data(), uint32_t(bodyVertexNormals.size()));
	}

    // Set neutral joints
    constexpr float rad2deg = float(180.0 / CARBON_PI);

    uint16_t numJoints = m->rigGeometry->NumJoints();

    Eigen::Matrix<float, 3, -1> jointTranslations(3, numJoints);
    Eigen::Matrix<float, 3, -1> jointRotations(3, numJoints);

    const auto& jointHierarchy = m->rigGeometry->GetJointParentIndices();

    const auto getJointParent = [&jointHierarchy](std::uint16_t jointIndex) {
            return jointHierarchy[jointIndex];
        };

    const std::vector<Eigen::Transform<float, 3, Eigen::Affine>>& jointMatrices = State.GetJointWorldMatrices();

    for (std::uint16_t jointIndex = 0; jointIndex < numJoints; jointIndex++)
    {
        Eigen::Transform<float, 3, Eigen::Affine> localTransform;
        const int parentJointIndex = getJointParent(jointIndex);
        if (parentJointIndex >= 0)
        {
            auto parentTransform = jointMatrices[parentJointIndex];
            localTransform = parentTransform.inverse() * jointMatrices[jointIndex];
        }
        else
        {
            localTransform = jointMatrices[jointIndex];
        }

        jointTranslations.col(jointIndex) = localTransform.translation();
        jointRotations.col(jointIndex) = rad2deg * RotationMatrixToEulerXYZ<float>(localTransform.linear());
    }

    InOutDnaWriter->setNeutralJointTranslations((dna::Vector3*)jointTranslations.data(), numJoints);
    InOutDnaWriter->setNeutralJointRotations((dna::Vector3*)jointRotations.data(), numJoints);
}

void BodyShapeEditor::SetCustomGeometryToState(State& State, std::shared_ptr<const BodyGeometry<float>> Geometry, bool Fit)
{
    if (!Geometry) return;

    if (Fit)
    {
        FitToTargetOptions fitToTargetOptions;
        fitToTargetOptions.regularization = 1.0f;
        fitToTargetOptions.optimizeEdges = false;
        State.m->RawControls = SolveForTemplateMesh(Geometry->GetMesh(0), fitToTargetOptions);
        UpdateGuiFromRawControls(State);
        State.m->VertexDeltas.resize(3, 0);
        EvaluateState(State);
    }
    else
    {
        State.m->RigMeshes.resize(Geometry->GetNumLODs());
        for (int lod = 0; lod < Geometry->GetNumLODs(); ++lod) //
        {
            State.m->RigMeshes[lod].SetTriangles(m->meshTriangles[lod]);
            State.m->RigMeshes[lod].SetVertices(Geometry->GetMesh(lod).Vertices());
            State.m->RigMeshes[lod].CalculateVertexNormals(false, VertexNormalComputationType::AreaWeighted, /*stableNormalize=*/true);
        }
        State.m->JointWorldMatrices = Geometry->GetBindMatrices();
    }
}

const std::vector<std::string>& BodyShapeEditor::GetMixerNames() const
{
    return m->mixer->GetNames();
}

void BodyShapeEditor::SelectMixerBody(State& State, int idx)
{
    if (!m->mixer) { return; }

    State.m->RawControls = m->mixer->GetPcaCoefficients(idx);

    if (State.m->UseMixer)
    {
        Eigen::SparseVector<float> mixerWeights((int)m->mixer->GetNames().size());
        mixerWeights.insert(idx) = 1.0f;
        State.m->VertexDeltas = m->mixer->EvaluateDelta(mixerWeights);
    }
    else
    {
        State.m->VertexDeltas.resize(3, 0);
    }
    EvaluateState(State);
}

std::vector<std::string> BodyShapeEditor::GetRegionNames() const
{
    return m->regionNames;
}

bool BodyShapeEditor::Blend(State& state, int RegionIndex, const std::vector<std::pair<float, const State*>>& States, BodyAttribute Type)
{
    const int numRegions = (int)m->regionNames.size();
    Eigen::VectorXf rawControls = state.m->RawControls;
    Eigen::Matrix3Xf VertexDeltas = state.m->VertexDeltas;
    if (VertexDeltas.size() == 0)
    {
        VertexDeltas = Eigen::Matrix3Xf::Zero(3, m->rigGeometry->GetMesh(0).NumVertices());
    }

    auto BlendRegion = [&](int idx) {
        if (idx < 0 || idx >= (int)m->regionNames.size()) return;
        for(const auto& [alpha, otherState] : States)
        {
            if (Type == BodyAttribute::Skeleton || Type == BodyAttribute::Both)
            {
                auto it = m->skeletonPcaControls.find(m->regionNames[idx]);
                if (it != m->skeletonPcaControls.end())
                {
                    rawControls(it->second) += alpha * (otherState->m->RawControls(it->second) - rawControls(it->second));
                }
            }
            if (Type == BodyAttribute::Shape || Type == BodyAttribute::Both)
            {
                auto it = m->shapePcaControls.find(m->regionNames[idx]);
                if (it != m->shapePcaControls.end())
                {
                    rawControls(it->second) += alpha * (otherState->m->RawControls(it->second) - rawControls(it->second));
                }

                if (otherState->m->VertexDeltas.size() > 0 || state.m->VertexDeltas.size() > 0)
                {
                    auto it2 =  m->partWeights.find(m->regionNames[idx]);
                    if (it2 != m->partWeights.end())
                    {
                        for (const auto& [vID, weight] : it2->second.NonzeroVerticesAndWeights())
                        {
                            if (vID < otherState->m->VertexDeltas.cols() && vID < state.m->VertexDeltas.cols())
                            {
                                VertexDeltas.col(vID) += weight * alpha * (otherState->m->VertexDeltas.col(vID) - state.m->VertexDeltas.col(vID));
                            }
                            else if (vID < otherState->m->VertexDeltas.cols())
                            {
                                VertexDeltas.col(vID) += weight * alpha * (otherState->m->VertexDeltas.col(vID));
                            }
                            else
                            {
                                VertexDeltas.col(vID) -= weight * alpha * (state.m->VertexDeltas.col(vID));
                            }
                        }
                    }
                }
            }
        }
    };

    if (RegionIndex < 0 || RegionIndex >= numRegions)
    {
        for (int idx = 0; idx < numRegions; ++idx)
        {
            BlendRegion(idx);
        }
    }
    else
    {
        BlendRegion(RegionIndex);
        if (state.m->UseSymmetry)
        {
            auto it = m->symmetricPartMapping.find(m->regionNames[RegionIndex]);
            if (it != m->symmetricPartMapping.end())
            {
                const int SymmetricRegionIndex = GetItemIndex(m->regionNames, it->second);
                if (SymmetricRegionIndex != RegionIndex && SymmetricRegionIndex >= 0)
                {
                    BlendRegion(SymmetricRegionIndex);
                }
            }
        }
    }

    state.m->RawControls = rawControls;
    if (VertexDeltas.squaredNorm() > 0)
    {
        state.m->VertexDeltas = VertexDeltas;
    }
    else
    {
        state.m->VertexDeltas.resize(3, 0);
    }

    UpdateGuiFromRawControls(state);
    EvaluateState(state);

    return true;
}

void BodyShapeEditor::GetVertexInfluenceWeights(const State& state, std::vector<SparseMatrix<float>>& vertexInfluenceWeights) const
{
    if (!m->mixer)
    {
        CARBON_CRITICAL("There must be a Mixer present in order to get skinning weights");
    }

    vertexInfluenceWeights.resize(size_t(NumLODs()));

    DiffData<float> guiControls(state.m->CurrentPose);
    const DiffData<float> rawControls = m->rigLogic->EvaluateRawControls(guiControls);
    vertexInfluenceWeights.resize(NumLODs());
    vertexInfluenceWeights[0] = m->mixer->EvaluateSkin(m->mixer->GetWeights(rawControls.Value()), GetMaxSkinWeights()[0]);

    // now propagate the skinning weights to higher lods
    std::map<std::string, std::vector<BarycentricCoordinates<float>>> lod0MeshClosestPointBarycentricCoordinates;
    m->combinedLodGenerationData->GetDriverMeshClosestPointBarycentricCoordinates(lod0MeshClosestPointBarycentricCoordinates);

    for (int lod = 1; lod < NumLODs(); ++lod)
    {
        std::vector<BarycentricCoordinates<float>> curLodBarycentricCoordinates = lod0MeshClosestPointBarycentricCoordinates.at(
            m->combinedLodGenerationData->HigherLodMeshNames()[lod - 1]);
        skinningweightutils::PropagateSkinningWeightsToHigherLOD<float>(curLodBarycentricCoordinates,
                                                                        m->combinedBodyArchetypeRigGeometry->GetMesh(0).Vertices(),
                                                                        vertexInfluenceWeights[0],
                                                                        m->jointSkinningWeightLodPropagationMap[lod - 1],
                                                                        *m->combinedBodyArchetypeRigGeometry,
                                                                        GetMaxSkinWeights()[size_t(lod)],
                                                                        vertexInfluenceWeights[size_t(lod)]);
    }
}

int BodyShapeEditor::GetJointIndex(const std::string& JointName) const
{
    return m->combinedBodyArchetypeRigGeometry->GetJointIndex(JointName);
}

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
