// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include <bodyshapeeditor/BodyPatchBlendModel.h>
#include <bodyshapeeditor/SparseMatrixPCA.h>

#include <carbon/common/Log.h>
#include <carbon/utils/TaskThreadPool.h>
#include <nrr/PatchBlendModel.h>
#include <nrr/RigFitting.h>
#include <nrr/VertexWeights.h>
#include <rig/BodyGeometry.h>
#include <rig/BodyLogic.h>
#include <rig/RigLogicDNAResource.h>

#include <dna/BinaryStreamReader.h>
#include <pma/PolyAllocator.h>
#include <pma/ScopedPtr.h>
#include <trio/streams/FileStream.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <random>
#include <vector>

CARBON_NAMESPACE_BEGIN(TITAN_NAMESPACE)

struct BodyPatchBlendModel::State::Impl
{
    PatchBlendModel<float>::State patchState;
};

BodyPatchBlendModel::State::State() : m(std::make_unique<Impl>()) {}
BodyPatchBlendModel::State::~State() = default;
BodyPatchBlendModel::State::State(State&&) = default;
BodyPatchBlendModel::State& BodyPatchBlendModel::State::operator=(State&&) = default;
BodyPatchBlendModel::State::State(const State& other) : m(std::make_unique<Impl>(*other.m)) {}
BodyPatchBlendModel::State& BodyPatchBlendModel::State::operator=(const State& other)
{
    if (this != &other) { m = std::make_unique<Impl>(*other.m); }
    return *this;
}

struct BodyPatchBlendModel::Private
{
    std::shared_ptr<PatchBlendModel<float>> patch;
    std::unique_ptr<PatchBlendModelDataManipulator<float>> manip;
    std::unique_ptr<FastPatchModelFitting<float>> fitter;
    std::shared_ptr<TaskThreadPool> threadPool;
    std::shared_ptr<BodyGeometry<float>> archetype;
    std::shared_ptr<BodyLogic<float>> archetypeLogic;         // for the archetype RBF joint matrix fallback
    std::shared_ptr<const RigLogicDNAResource> dnaResource;   // keep alive: manip holds the reader
    std::optional<SparseMatrixPCA> skinModel;                 // optional; driven by concatenated patch weights
    std::optional<SparseMatrixPCA> rbfModel;                  // optional
    int numMeshVertices = 0;
    int numJoints = 0;
};

BodyPatchBlendModel::BodyPatchBlendModel() : m(std::make_unique<Private>()) {}
BodyPatchBlendModel::~BodyPatchBlendModel() = default;
BodyPatchBlendModel::BodyPatchBlendModel(BodyPatchBlendModel&&) = default;
BodyPatchBlendModel& BodyPatchBlendModel::operator=(BodyPatchBlendModel&&) = default;

namespace
{
bool LoadSparsePca(const std::string& path, std::optional<SparseMatrixPCA>& out)
{
    if (!std::filesystem::exists(path)) { return false; }
    auto stream = pma::makeScoped<trio::FileStream>(path.c_str(), trio::FileStream::AccessMode::Read, trio::FileStream::OpenMode::Binary);
    stream->open();
    SparseMatrixPCA model;
    model.ReadFromStream(stream.get());
    out = std::move(model);
    return true;
}

// clamp negatives to zero and renormalise each vertex row to sum to 1 (valid skin weights)
void RenormaliseSkin(SparseMatrix<float>& skin)
{
    for (int r = 0; r < skin.outerSize(); ++r)   // RowMajor: outer = vertex row
    {
        float sum = 0.0f;
        for (SparseMatrix<float>::InnerIterator it(skin, r); it; ++it)
        {
            if (it.value() < 0.0f) { it.valueRef() = 0.0f; }
            sum += it.value();
        }
        if (sum > 1e-8f)
        {
            for (SparseMatrix<float>::InnerIterator it(skin, r); it; ++it) { it.valueRef() /= sum; }
        }
    }
    skin.prune(0.0f);
}
}

void BodyPatchBlendModel::LoadFromDirectory(const std::string& dir)
{
    const std::filesystem::path base(dir);
    const std::string pbmPath = (base / "body.pbm").string();
    const std::string archetypePath = (base / "body_head_combined.dna").string();
    if (!std::filesystem::exists(pbmPath)) { CARBON_CRITICAL("missing {}", pbmPath); }
    if (!std::filesystem::exists(archetypePath)) { CARBON_CRITICAL("missing {}", archetypePath); }

    m->patch = std::make_shared<PatchBlendModel<float>>();
    m->patch->LoadModelBinary(pbmPath);
    m->threadPool = TaskThreadPool::GlobalInstance(/*createIfNotAvailable=*/true);
    m->fitter = std::make_unique<FastPatchModelFitting<float>>();
    m->fitter->Init(m->patch, m->threadPool);

    m->dnaResource = RigLogicDNAResource::LoadDNA(archetypePath, /*retain=*/false);
    if (!m->dnaResource) { CARBON_CRITICAL("failed to load archetype dna {}", archetypePath); }
    const dna::Reader* reader = static_cast<const dna::Reader*>(m->dnaResource->Stream());
    m->manip = std::make_unique<PatchBlendModelDataManipulator<float>>(reader);

    auto memoryResource = MEM_RESOURCE;
    pma::PolyAllocator<BodyGeometry<float>> rgPolyAlloc { memoryResource };
    m->archetype = std::allocate_shared<BodyGeometry<float>>(rgPolyAlloc);
    if (!m->archetype->Init(m->dnaResource->Stream())) { CARBON_CRITICAL("failed to decode archetype geometry"); }
    pma::PolyAllocator<BodyLogic<float>> rlPolyAlloc { memoryResource };
    m->archetypeLogic = std::allocate_shared<BodyLogic<float>>(rlPolyAlloc);
    if (!m->archetypeLogic->Init(m->dnaResource->Stream())) { CARBON_CRITICAL("failed to decode archetype logic"); }

    m->numJoints = m->archetype->NumJoints();
    m->numMeshVertices = m->archetype->GetMesh(0).NumVertices();

    if (LoadSparsePca((base / "body_skin.binary").string(), m->skinModel)) { LOG_INFO("loaded body_skin.binary"); }
    if (LoadSparsePca((base / "body_rbf.binary").string(), m->rbfModel)) { LOG_INFO("loaded body_rbf.binary"); }
}

bool BodyPatchBlendModel::HasSkinModel() const { return m->skinModel.has_value(); }
bool BodyPatchBlendModel::HasRbfModel() const { return m->rbfModel.has_value(); }
int BodyPatchBlendModel::NumJoints() const { return m->numJoints; }
int BodyPatchBlendModel::NumMeshVertices() const { return m->numMeshVertices; }

BodyPatchBlendModel::State BodyPatchBlendModel::CreateState() const
{
    State s;
    s.m->patchState = m->patch->CreateState();
    return s;
}

Eigen::Matrix<float, 3, -1> BodyPatchBlendModel::DeformedVertices(const State& state) const
{
    const Eigen::Matrix<float, 3, -1> all = m->patch->DeformedVertices(state.m->patchState);
    return m->manip->GetMeshVertices(all, 0);
}

Eigen::Matrix<float, 3, -1> BodyPatchBlendModel::JointPositions(const State& state) const
{
    const Eigen::Matrix<float, 3, -1> all = m->patch->DeformedVertices(state.m->patchState);
    return m->manip->GetJointDeltas(all);
}

Mesh<float> BodyPatchBlendModel::EvaluateMesh(const State& state) const
{
    Mesh<float> mesh = m->archetype->GetMesh(0);
    mesh.SetVertices(DeformedVertices(state));
    mesh.Triangulate();   // body mesh is quads; normals require triangles
    mesh.CalculateVertexNormals();
    return mesh;
}

void BodyPatchBlendModel::RandomizeIdentity(State& state, float stddev, unsigned int seed) const
{
    std::mt19937 rng(seed);
    std::normal_distribution<float> dist(0.0f, stddev);
    for (int i = 0; i < m->patch->NumPatches(); ++i)
    {
        const int n = m->patch->NumPcaModesForPatch(i);
        Eigen::VectorXf w(n);
        for (int k = 0; k < n; ++k) { w[k] = dist(rng); }
        state.m->patchState.SetPatchPcaWeights(i, w);
    }
}

void BodyPatchBlendModel::SetUniformScale(State& state, float scale) const
{
    for (int i = 0; i < m->patch->NumPatches(); ++i) { state.m->patchState.SetPatchScale(i, scale); }
}

void BodyPatchBlendModel::ResetIdentity(State& state) const
{
    state.m->patchState = m->patch->CreateState();
}

BodyPatchBlendModel::State BodyPatchBlendModel::FitToStacked(const Eigen::Matrix<float, 3, -1>& targetJointsAndMesh)
{
    State s;
    s.m->patchState = m->patch->CreateState();
    m->fitter->UpdateMask(VertexWeights<float>(Eigen::VectorXf::Ones(m->patch->NumVertices())));
    FastPatchModelFitting<float>::Settings settings;
    settings.withScale = true;
    settings.fixedRegion = 0;
    m->fitter->Fit(s.m->patchState, targetJointsAndMesh, settings);
    return s;
}

BodyPatchBlendModel::State BodyPatchBlendModel::FitToMesh(const Eigen::Matrix<float, 3, -1>& targetMeshVertices)
{
    // build a [joints | mesh] target: joints are placeholders (masked out), mesh = target
    Eigen::Matrix<float, 3, -1> target(3, m->numJoints + m->numMeshVertices);
    target.leftCols(m->numJoints).setZero();
    target.rightCols(m->numMeshVertices) = targetMeshVertices;

    Eigen::VectorXf mask = Eigen::VectorXf::Ones(m->patch->NumVertices());
    mask.head(m->numJoints).setZero();   // don't constrain joints; the model infers them

    State s;
    s.m->patchState = m->patch->CreateState();
    m->fitter->UpdateMask(VertexWeights<float>(mask));
    FastPatchModelFitting<float>::Settings settings;
    settings.withScale = true;
    settings.fixedRegion = 0;
    m->fitter->Fit(s.m->patchState, target, settings);
    return s;
}

SparseMatrix<float> BodyPatchBlendModel::SkinWeights(const State& state, int /*maxInfluences*/) const
{
    if (!m->skinModel)
    {
        return m->archetype->GetVertexInfluenceWeights(0);
    }
    SparseMatrix<float> skin = m->skinModel->calculateResult(state.m->patchState.ConcatenatePatchPcaWeights());
    RenormaliseSkin(skin);
    return skin;
}

SparseMatrix<float> BodyPatchBlendModel::RbfJointMatrix(const State& state) const
{
    if (!m->rbfModel)
    {
        return m->archetypeLogic->GetRbfJointMatrix(0);
    }
    return m->rbfModel->calculateResult(state.m->patchState.ConcatenatePatchPcaWeights());
}

const PatchBlendModel<float>& BodyPatchBlendModel::Patch() const { return *m->patch; }
const PatchBlendModelDataManipulator<float>& BodyPatchBlendModel::Manipulator() const { return *m->manip; }

CARBON_NAMESPACE_END(TITAN_NAMESPACE)
