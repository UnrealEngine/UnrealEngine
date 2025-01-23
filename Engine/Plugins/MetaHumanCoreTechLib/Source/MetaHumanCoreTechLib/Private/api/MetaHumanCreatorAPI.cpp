// Copyright Epic Games, Inc. All Rights Reserved.

#include <MetaHumanCreatorAPI.h>
#include <Common.h>

#include <carbon/Algorithm.h>
#include <carbon/io/JsonIO.h>
#include <carbon/io/Utils.h>
#include <carbon/utils/TaskThreadPool.h>
#include <rig/Rig.h>
#include <rig/RigUtils.h>
#include <nrr/DmtModel.h>
#include <nrr/MeshLandmarks.h>
#include <nrr/PatchBlendModel.h>
#include <nrr/VertexWeights.h>
#include <nrr/RigFitting.h>

#include <filesystem>
#include <random>
#include <numeric>

#include <dna/Reader.h>
#include <dna/BinaryStreamReader.h>

#include <nls/serialization/EigenSerialization.h>

using namespace TITAN_NAMESPACE;

namespace TITAN_API_NAMESPACE
{

namespace
{

VertexWeights<float> LoadAndExtractMask(const std::string& maskFilename, const std::string& maskName, int numVertices)
{
    std::string maskFile = TITAN_NAMESPACE::ReadFile(maskFilename);
    const TITAN_NAMESPACE::JsonElement j = TITAN_NAMESPACE::ReadJson(maskFile);

    VertexWeights<float> mask;
    mask.Load(j, maskName, numVertices);

    return mask;
}

std::vector<int> GetSymmetricIndices(const std::vector<int>& vertexIndices, const std::vector<int>& symmetry)
{
    std::vector<int> out(vertexIndices.size(), -1);
    if (symmetry.size() > 0)
    {
        for (size_t j = 0; j < vertexIndices.size(); ++j)
        {
            const int vID = vertexIndices[j];
            const int sym_vID = symmetry[vID];
            if (sym_vID == vID)
            {
                out[j] = (int)j;
            }
            else
            {
                const int sym_j = TITAN_NAMESPACE::GetItemIndex(vertexIndices, sym_vID);
                out[j] = sym_j;
                if (sym_j < 0)
                {
                    CARBON_CRITICAL("symmetries are defined but landmarks are not symmetric: {} vs {}", vID, sym_vID);
                }
            }
        }
    }
    return out;
}

struct DmtLandmarkData
{
    std::vector<int> vertexIndices;
    std::vector<int> symmetries; //!< symmetry mapping with indices into @see vertexIndices
    int selectedIndex{ -1 };
    Eigen::Matrix3Xf landmarkPositions;

    int GetSymmetricIndex(int idx) const
    {
        return (idx >= 0 && idx < (int)vertexIndices.size() && symmetries.size() == vertexIndices.size()) ? symmetries[idx] : -1;
    }
};

struct DmtGizmoData
{
    std::vector<int> vertexIndices;
    std::vector<int> symmetries; //!< symmetry mapping with indices into @see vertexIndices
    int selectedIndex{ -1 };

    int GetSymmetricIndex(int idx) const
    {
        return (idx >= 0 && idx < (int)vertexIndices.size() && symmetries.size() == vertexIndices.size()) ? symmetries[idx] : -1;
    }
    bool HasSymmetry() const { return vertexIndices.size() == symmetries.size(); }
};

struct DmtSettings
{
    //! whether to use symmetric modeling
    bool symmetricDmt = true;
    //! whether to run inverse dmt in canonical space (faster)
    bool inverseDmtInCanonicalSpace = true;
    //! whether to use a single region per landmark
    bool singleRegionPerLandmark = true;
    //! regularization parameter for dmt
    float dmtRegularization = 0.03f;
};

struct FittingSettings
{
    //! region/patch that is fixed rigidly when evaluating PatchBlendModel
    int fixedRegion = 13;
    //! number of iterations
    int numIterations = 3;
};

struct EvaluationSettings
{
    //! whether to apply rigid and scale to evaluated data
    bool applyRigid = false;
    //! whether to apply per-vertex delta to evaluated data
    bool applyDeltas = true;
};

struct RigInterfaceSettings
{
    bool applyCalibration = false;
};

bool LoadLandmarksAndGizmos(const std::string& filename,
                            const RigGeometry<float>& rigGeometry,
                            const PatchBlendModel<float>& patchBlendModel,
                            const std::vector<int>& symmetries,
                            DmtGizmoData& dmtGizmoData,
                            DmtLandmarkData& dmtLandmarkData)
{
    if (!std::filesystem::exists(filename))
    {
        LOG_ERROR("Failed to load mesh landmarks. File not existing on specified path.");
        return false;
    }

    const int meshIndex = 0;
    const std::string meshName = rigGeometry.GetMeshName(meshIndex);

    auto meshLandmarks = std::make_shared<MeshLandmarks<float>>();
    meshLandmarks->Load(filename, rigGeometry.GetMesh(meshName), meshName);

    const auto landmarkIndicesSet = meshLandmarks->GetAllVertexIndices();
    const auto landmarksByName = meshLandmarks->LandmarksBarycentricCoordinates();

    if (landmarkIndicesSet.size() != landmarksByName.size())
    {
        CARBON_CRITICAL("LoadLandmarks failed. Landmarks for DMT file currently only supports basic landmarks.");
    }

    const int numRegions = patchBlendModel.NumPatches();


    dmtGizmoData = DmtGizmoData();
    dmtLandmarkData = DmtLandmarkData();

    dmtGizmoData.vertexIndices.resize(numRegions);
    dmtLandmarkData.vertexIndices.clear();

    for (auto [name, baryCoord] : landmarksByName)
    {
        if (name.find("landmark") != std::string::npos)
        {
            dmtLandmarkData.vertexIndices.push_back(baryCoord.Index(0));
        }
        if (name.find("gizmo") != std::string::npos)
        {
            for (int r = 0; r < numRegions; ++r)
            {
                auto regionName = patchBlendModel.PatchName(r);
                std::string jsonRegionName = name.substr(6, name.size());
                if (jsonRegionName == regionName)
                {
                    dmtGizmoData.vertexIndices[r] = baryCoord.Index(0);
                }
            }
        }
    }

    dmtLandmarkData.landmarkPositions = Eigen::Matrix3Xf::Zero(3, (int)dmtLandmarkData.vertexIndices.size());

    dmtLandmarkData.symmetries = GetSymmetricIndices(dmtLandmarkData.vertexIndices, symmetries);
    dmtGizmoData.symmetries = GetSymmetricIndices(dmtGizmoData.vertexIndices, symmetries);

    return true;
}

} // namespace

struct MetaHumanCreatorAPI::Settings::Private
{
    DmtSettings dmtSettings;
    FittingSettings fittingSettings;
    EvaluationSettings evaluationSettings;
    RigInterfaceSettings rigInterfaceSettings;
};

struct MetaHumanCreatorAPI::State::Private
{
    std::shared_ptr<const MetaHumanCreatorAPI> mhcApi;
    std::shared_ptr<const PatchBlendModel<float>::State> state;
    std::shared_ptr<const MetaHumanCreatorAPI::Settings> settings;

    std::shared_ptr<const DmtGizmoData> dmtGizmoData;
    std::shared_ptr<const DmtLandmarkData> dmtLandmarkData;
    std::shared_ptr<const DmtModel<float>> dmtModel;

    //! delta between between coeffs from a state and the coeffs from inverse dmt
    std::shared_ptr<const Eigen::VectorXf> inverseDmtCoeffsDelta;

    //! additional vertex delta
    std::shared_ptr<const Eigen::Matrix<float, 3, -1>> vertexDelta;

    //! alignment to target - when doing a fit
    std::shared_ptr<const std::pair<float, Affine<float,3,3>>> alignmentToTarget;
};


struct MetaHumanCreatorAPI::Private
{
    std::shared_ptr<TaskThreadPool> threadPool;

    std::shared_ptr<PatchBlendModel<float>> patchBlendModel;
    std::shared_ptr<PatchBlendModelDataManipulator<float>> patchBlendModelDataManipulator;

    std::map<std::string, PatchBlendModel<float>::State> presets;

    std::vector<int> symmetries;

    VertexWeights<float> neckMask;

    std::shared_ptr<const PatchBlendModel<float>::State> defaultState;
    std::shared_ptr<const MetaHumanCreatorAPI::Settings> defaultSettings;
    std::shared_ptr<const DmtGizmoData> defaultDmtGizmoData;
    std::shared_ptr<const DmtLandmarkData> defaultDmtLandmarkData;
    std::shared_ptr<const DmtModel<float>> defaultDmtModel;

    void InverseDmt(State& state);
};

void MetaHumanCreatorAPI::Private::InverseDmt(State& state)
{
    auto newDmtLandmarkData = std::make_shared<DmtLandmarkData>(*state.m->dmtLandmarkData);
    // calculate the optimal dmt landmark positions to best approximate the input state
    newDmtLandmarkData->landmarkPositions = state.m->dmtModel->InverseDmt(*state.m->state, state.m->settings->m->dmtSettings.inverseDmtInCanonicalSpace);
    // calculate forward dmt based on the inverse dmt result
    auto inverseDmtCoeffs = state.m->dmtModel->ForwardDmt(newDmtLandmarkData->landmarkPositions);
    // keep the delta between input coeffs and dmt coeffs to make sure that dmt modeling does not "destroy" the state
    state.m->inverseDmtCoeffsDelta = std::make_shared<Eigen::VectorXf>(state.m->state->ConcatenatePatchPcaWeights() - inverseDmtCoeffs);
    state.m->dmtLandmarkData = newDmtLandmarkData;
}

MetaHumanCreatorAPI::MetaHumanCreatorAPI()
    : m(new Private())
{}

MetaHumanCreatorAPI::~MetaHumanCreatorAPI()
{
    delete m;
}

std::shared_ptr<const MetaHumanCreatorAPI> MetaHumanCreatorAPI::CreateMHCApi(dna::Reader* InDnaReader, const char* InMhcDataPath, int numThreads)
{
    try
    {
        TITAN_RESET_ERROR;
        TITAN_CHECK_OR_RETURN(InDnaReader, nullptr, "dna archetype is not valid");
        dna::BinaryStreamReader* Impl = static_cast<dna::BinaryStreamReader*>(InDnaReader);
        TITAN_CHECK_OR_RETURN(Impl, nullptr, "dna archetype implementation is not valid");
        TITAN_CHECK_OR_RETURN(InMhcDataPath, nullptr, "model path is not valid");

        const std::string PCAPath = (std::filesystem::path(InMhcDataPath) / "geo_and_bindpose.pca").string();
        const std::string PresetsPath = (std::filesystem::path(InMhcDataPath) / "presets.json").string();
        const std::string LandmarksPath = (std::filesystem::path(InMhcDataPath) / "landmarks_config.json").string();
        const std::string SymmetryPath = (std::filesystem::path(InMhcDataPath) / "symmetry.json").string();
        const std::string MaskPath = (std::filesystem::path(InMhcDataPath) / "neck_exclusion.json").string();

        std::shared_ptr<MetaHumanCreatorAPI> mhcApi(new MetaHumanCreatorAPI);

        if (numThreads != 0)
        {
            mhcApi->m->threadPool = std::make_shared<TaskThreadPool>(numThreads);
        }

        mhcApi->m->patchBlendModel = std::make_shared<PatchBlendModel<float>>(mhcApi->m->threadPool);
        mhcApi->m->patchBlendModel->LoadModelBinary(PCAPath);

        mhcApi->m->patchBlendModelDataManipulator = std::make_shared<PatchBlendModelDataManipulator<float>>(Impl);

        const Eigen::Matrix<float, 3, -1> baseVertices = mhcApi->m->patchBlendModel->BaseVertices();

        if (std::filesystem::exists(PresetsPath))
        {
            const auto json = TITAN_NAMESPACE::ReadJson(TITAN_NAMESPACE::ReadFile(PresetsPath));
            mhcApi->m->presets.clear();
            for (const auto& [name, obj] : json.Object())
            {
                mhcApi->m->presets[name].FromJson(obj);
            }
        }

        auto rigGeometry = std::make_shared<RigGeometry<float>>();
        TITAN_CHECK_OR_RETURN(rigGeometry->Init(Impl, true), nullptr, "cannot load rig geometry");
        const int meshIndex = 0;
        const std::string meshName = rigGeometry->GetMeshName(meshIndex);

        if (std::filesystem::exists(MaskPath))
        {
            mhcApi->m->neckMask = LoadAndExtractMask(MaskPath, "dna_estimator", rigGeometry->GetMesh(meshIndex).NumVertices());
        }
        else
        {
            mhcApi->m->neckMask = VertexWeights<float>(Eigen::VectorXf::Ones(rigGeometry->GetMesh(meshIndex).NumVertices()));
        }


        const auto symmetryJson = TITAN_NAMESPACE::ReadJson(TITAN_NAMESPACE::ReadFile(SymmetryPath));
        if (symmetryJson.Contains("symmetry"))
        {
            if (symmetryJson["symmetry"].IsObject())
            {
                mhcApi->m->symmetries = symmetryJson["symmetry"].Get<std::map<std::string, std::vector<int>>>()[meshName];
            }
            else
            {
                mhcApi->m->symmetries = symmetryJson["symmetry"].Get<std::vector<int>>();
            }
        }

        auto defaultSettings = std::make_shared<MetaHumanCreatorAPI::Settings>();
        auto defaultDmtGizmoData = std::make_shared<DmtGizmoData>();
        auto defaultDmtLandmarkData = std::make_shared<DmtLandmarkData>();

        LoadLandmarksAndGizmos(LandmarksPath, *rigGeometry, *mhcApi->m->patchBlendModel, mhcApi->m->symmetries, *defaultDmtGizmoData, *defaultDmtLandmarkData);

        defaultSettings->m->dmtSettings.symmetricDmt = defaultDmtGizmoData->HasSymmetry();

        auto firstMeshBaseVertices = mhcApi->m->patchBlendModelDataManipulator->GetMeshVertices(baseVertices, 0);
        defaultDmtLandmarkData->landmarkPositions = firstMeshBaseVertices(Eigen::all, defaultDmtLandmarkData->vertexIndices);

        mhcApi->m->defaultState = std::make_shared<PatchBlendModel<float>::State>(mhcApi->m->patchBlendModel->CreateState());
        mhcApi->m->defaultDmtModel = std::make_shared<DmtModel<float>>(mhcApi->m->patchBlendModel,
                                                                                  defaultDmtLandmarkData->vertexIndices,
                                                                                  mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first,
                                                                                  defaultSettings->m->dmtSettings.singleRegionPerLandmark,
                                                                                  defaultSettings->m->dmtSettings.dmtRegularization,
                                                                                  mhcApi->m->threadPool);
        mhcApi->m->defaultSettings = defaultSettings;
        mhcApi->m->defaultDmtGizmoData = defaultDmtGizmoData;
        mhcApi->m->defaultDmtLandmarkData = defaultDmtLandmarkData;

        return mhcApi;
    }
    catch (const std::exception& e)
    {
        TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to initialize: {}", e.what()).c_str());
        return nullptr;
    }
}

void TITAN_API MetaHumanCreatorAPI::SetNumThreads(int numThreads)
{
    m->threadPool->SetNumThreads(numThreads);
}

int TITAN_API MetaHumanCreatorAPI::GetNumThreads() const
{
    return (int)m->threadPool->NumThreads();
}

std::shared_ptr<MetaHumanCreatorAPI::State> MetaHumanCreatorAPI::CreateState() const
{
    try
    {
        TITAN_RESET_ERROR;
        auto state = std::shared_ptr<MetaHumanCreatorAPI::State>(new MetaHumanCreatorAPI::State());
        state->m->mhcApi = shared_from_this();
        state->m->state = m->defaultState;
        state->m->settings = m->defaultSettings;
        state->m->dmtModel = m->defaultDmtModel;
        state->m->dmtGizmoData = m->defaultDmtGizmoData;
        state->m->dmtLandmarkData = m->defaultDmtLandmarkData;
        return state;
    }
    catch (const std::exception& e)
    {
        TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to create state: {}", e.what()).c_str());
        return nullptr;
    }
}

int MetaHumanCreatorAPI::NumVertices() const
{
    return m->patchBlendModel ? m->patchBlendModel->NumVertices() : 0;
}

const std::vector<int>& MetaHumanCreatorAPI::GetVertexSymmetries() const
{
    return m->symmetries;
}

bool MetaHumanCreatorAPI::Evaluate(const State& State, float* OutVertices) const
{
    if (!OutVertices) return false;

    try
    {
        TITAN_RESET_ERROR;
        auto Vertices = m->patchBlendModel->DeformedVertices(*State.m->state);
        if (State.m->settings->m->evaluationSettings.applyDeltas && State.m->vertexDelta && (State.m->vertexDelta->cols() == Vertices.cols()))
        {
            Vertices += *(State.m->vertexDelta);
        }
        if (State.m->settings->m->evaluationSettings.applyRigid && State.m->alignmentToTarget)
        {
            const auto &scale = State.m->alignmentToTarget->first;
            const auto &rigid = State.m->alignmentToTarget->second;
            Vertices = scale * rigid.Transform(Vertices);
        }
        memcpy(OutVertices, Vertices.data(), sizeof(float) * Vertices.size());
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to evaluate state: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::GetVertex(const float* InVertices, int DNAMeshIndex, int DNAVertexIndex, float OutVertexXYZ[3]) const
{
    try
    {
        TITAN_RESET_ERROR;
        int startIndex = m->patchBlendModelDataManipulator->GetRangeForMeshIndex(DNAMeshIndex).first;
        for (int k = 0; k < 3; ++k)
        {
            OutVertexXYZ[k] = InVertices[3 * (startIndex + DNAVertexIndex) + k];
        }
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to get vertex: {}", e.what());
    }
}

std::vector<std::string> MetaHumanCreatorAPI::GetPresetNames() const
{
    std::vector<std::string> names;
    for (const auto& [name, _] : m->presets)
    {
        names.push_back(name);
    }
    return names;
}

MetaHumanCreatorAPI::State::State()
    : m(new Private())
{}

MetaHumanCreatorAPI::State::~State()
{
    delete m;
}

MetaHumanCreatorAPI::State::State(const State& other)
    : m(new Private(*other.m))
{}

std::shared_ptr<MetaHumanCreatorAPI::State> MetaHumanCreatorAPI::State::Clone() const
{
    try
    {
        TITAN_RESET_ERROR;
        return std::shared_ptr<MetaHumanCreatorAPI::State>(new MetaHumanCreatorAPI::State(*this));
    }
    catch (const std::exception& e)
    {
        TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to clone state: {}", e.what()).c_str());
        return nullptr;
    }
}

int MetaHumanCreatorAPI::State::NumGizmos() const
{
    return (int)m->dmtGizmoData->vertexIndices.size();
}

bool MetaHumanCreatorAPI::State::EvaluateGizmos(const float* InVertices, float* OutGizmos) const
{
    try
    {
        TITAN_RESET_ERROR;
        int startIndex = m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first;
        for (int gizmoIndex = 0; gizmoIndex < (int)m->dmtGizmoData->vertexIndices.size(); ++gizmoIndex)
        {
            for (int k = 0; k < 3; ++k)
            {
                OutGizmos[3 * gizmoIndex + k] = InVertices[3 * (startIndex + m->dmtGizmoData->vertexIndices[gizmoIndex]) + k];
            }
        }
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to evaluate gizmos: {}", e.what());
    }
}

int MetaHumanCreatorAPI::State::NumLandmarks() const
{
    return (int)m->dmtLandmarkData->vertexIndices.size();
}

bool MetaHumanCreatorAPI::State::EvaluateLandmarks(const float* InVertices, float* OutLandmarks) const
{
    try
    {
        TITAN_RESET_ERROR;
        int startIndex = m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first;
        for (int landmarkIndex = 0; landmarkIndex < (int)m->dmtLandmarkData->vertexIndices.size(); ++landmarkIndex)
        {
            for (int k = 0; k < 3; ++k)
            {
                OutLandmarks[3 * landmarkIndex + k] = InVertices[3 * (startIndex + m->dmtLandmarkData->vertexIndices[landmarkIndex]) + k];
            }
        }
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to evaluate landmarks: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::FitToTarget(const float* InVertices, int NumVertices)
{
    try
    {
        TITAN_RESET_ERROR;

        NeutralPoseFittingParams<float> params;
        params.fixedRegion = m->settings->m->fittingSettings.fixedRegion;
        params.numIterations = m->settings->m->fittingSettings.numIterations;

        auto& patchBlendModel = m->mhcApi->m->patchBlendModel;
        auto modelDataManipulator = m->mhcApi->m->patchBlendModelDataManipulator;
        // TODO: this is now limited to only use head mesh but we can definitely use all of the target assets we have.
        // to be revisited
        const int numHeadVerticesInModel = modelDataManipulator->GetRangeForMeshIndex(0).second - modelDataManipulator->GetRangeForMeshIndex(0).first;
        if (numHeadVerticesInModel != NumVertices)
        {
            TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to fit to target. Vertex number mismatch.").c_str());
            return false;
        }

        Eigen::Matrix3Xf TargetVerticesMap = Eigen::Map<const Eigen::Matrix<float, 3, -1, Eigen::ColMajor>>(
            InVertices,
            3,
            NumVertices)
                                                 .template cast<float>();

        std::vector<int> reductionIndices(NumVertices);
        std::vector<int> headMeshIndices(m->mhcApi->m->neckMask.NumVertices());

        const int headLod0MeshIndex = 0;

        const int startingPos = modelDataManipulator->GetRangeForMeshIndex(headLod0MeshIndex).first;
        std::iota(reductionIndices.begin(), reductionIndices.end(), startingPos);
        std::iota(headMeshIndices.begin(), headMeshIndices.end(), startingPos);

        Eigen::VectorXf targetMask = Eigen::VectorXf::Ones(NumVertices);
        targetMask.head(m->mhcApi->m->neckMask.NumVertices()) = m->mhcApi->m->neckMask.Weights();

        auto reducedPatchBlendModel = patchBlendModel->Reduce(reductionIndices);
        const Eigen::Matrix<float, 3, -1> reducedBaseVertices = reducedPatchBlendModel->BaseVertices();

        VertexWeights<float> weights(targetMask);

        Eigen::Matrix<float, 3, -1> procrustesSrc = Eigen::Matrix<float, 3, -1>::Zero(3, weights.NonzeroVertices().size());
        Eigen::Matrix<float, 3, -1> procrustesDst = Eigen::Matrix<float, 3, -1>::Zero(3, weights.NonzeroVertices().size());

        for (int i = 0; i < (int)weights.NonzeroVertices().size(); ++i)
        {
            procrustesSrc.col(i) = reducedBaseVertices.col(weights.NonzeroVertices()[i]);
            procrustesDst.col(i) = TargetVerticesMap.col(weights.NonzeroVertices()[i]);
        }

        auto [modelToTargetScale, modelToTargetRigid] = Procrustes<float, 3>::AlignRigidAndScale(procrustesSrc, procrustesDst);

        // scale target to model
        const auto targetToModelScale = 1.0f / modelToTargetScale;
        TargetVerticesMap = targetToModelScale * TargetVerticesMap;
        modelToTargetRigid.SetTranslation(targetToModelScale * modelToTargetRigid.Translation());

        std::vector<int> vtxIds(reducedBaseVertices.cols());
        std::iota(vtxIds.begin(), vtxIds.end(), 0);
        Eigen::VectorXi targetVtxIds = Eigen::Map<Eigen::VectorXi>(vtxIds.data(), vtxIds.size());

        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);
        auto patchBlendModelOptimizationState = patchBlendModel->CreateOptimizationState();

        // fit neutral
        modelToTargetRigid = NeutralPoseFittingOptimization<float>::RegisterPose(TargetVerticesMap,
            targetVtxIds,
            modelToTargetRigid,
            reducedPatchBlendModel,
            patchBlendModelOptimizationState,
            params,
            targetMask);

        patchBlendModelOptimizationState.CopyToState(*newState);

        m->state = newState;
        m->mhcApi->m->InverseDmt(*this);

        auto ModelVertices = m->mhcApi->m->patchBlendModel->DeformedVertices(*newState);
        std::shared_ptr<Eigen::Matrix3Xf> NewVtxDelta = std::make_shared<Eigen::Matrix3Xf>(Eigen::Matrix3Xf::Zero(3, ModelVertices.cols()));

        TargetVerticesMap = modelToTargetRigid.Inverse().Transform(TargetVerticesMap);

        for (int i = 0; i < (int)reductionIndices.size(); ++i)
        {
            int indexInFullModel = reductionIndices[i];
            NewVtxDelta->col(indexInFullModel) = TargetVerticesMap.col(i) - ModelVertices.col(indexInFullModel);
        }
        for (int i = 0; i < (int)headMeshIndices.size(); ++i)
        {
            int indexInFullModel = headMeshIndices[i];
            NewVtxDelta->col(indexInFullModel) *= m->mhcApi->m->neckMask.Weights()[i];
        }

        m->vertexDelta = NewVtxDelta;

        std::shared_ptr<std::pair<float, Affine<float, 3, 3>>> alignment = std::make_shared<std::pair<float, Affine<float, 3, 3>>>();
        alignment->first = modelToTargetScale;
        alignment->second = modelToTargetRigid;

        m->alignmentToTarget = alignment;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to fit to target: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::Reset()
{
    try
    {
        TITAN_RESET_ERROR;
        m->state = m->mhcApi->m->defaultState;
        m->vertexDelta.reset();
        m->mhcApi->m->InverseDmt(*this);
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to reset state: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::Serialize(std::string& OutArchive) const
{
    try
    {
        TITAN_RESET_ERROR;
        OutArchive.clear();
        TITAN_NAMESPACE::JsonElement StateJson(TITAN_NAMESPACE::JsonElement::JsonType::Object);

        int Version = 1;
        StateJson.Insert("Version", TITAN_NAMESPACE::JsonElement(Version));

        auto PcaWeights = m->state->ConcatenatePatchPcaWeights();
        StateJson.Insert("PcaWeights", io::ToJson(PcaWeights));

        TITAN_NAMESPACE::JsonElement PatchesJson(TITAN_NAMESPACE::JsonElement::JsonType::Object);

        for (int PatchIndex = 0; PatchIndex < m->state->NumPatches(); ++PatchIndex)
        {
            TITAN_NAMESPACE::JsonElement PatchJson(TITAN_NAMESPACE::JsonElement::JsonType::Object);
            Eigen::Vector3f Position = m->state->PatchTranslation(PatchIndex);
            Eigen::Vector3f Rotation = m->state->PatchRotationEulerDegrees(PatchIndex);

            PatchJson.Insert("Position", io::ToJson(Position));
            PatchJson.Insert("Rotation", io::ToJson(Rotation));

            const std::string PatchName = std::to_string(PatchIndex);
            PatchesJson.Insert(PatchName, std::move(PatchJson));
        }

        StateJson.Insert("Patches", std::move(PatchesJson));

        Eigen::VectorXi LandmarkIndices = Eigen::VectorXi::Zero(m->dmtLandmarkData->vertexIndices.size());
        for (int i = 0; i < (int)LandmarkIndices.size(); ++i)
        {
            LandmarkIndices[i] = m->dmtLandmarkData->vertexIndices[i];
        }

        StateJson.Insert("LandmarkIndices", io::ToJson(LandmarkIndices));

        if (m->vertexDelta && m->settings->ApplyPerVertexDeltaInEvaluation())
        {
            StateJson.Insert("VertexDelta", io::ToJson(*m->vertexDelta));
        }
        if (m->alignmentToTarget && m->settings->ApplyRigidInEvaluation())
        {
            StateJson.Insert("Rigid", io::ToJson(m->alignmentToTarget->second.Matrix()));
            StateJson.Insert("Scale", TITAN_NAMESPACE::JsonElement(m->alignmentToTarget->first));
        }

        TITAN_NAMESPACE::JsonElement SettingsJson(TITAN_NAMESPACE::JsonElement::JsonType::Object);
        SettingsJson.Insert("ApplyRigid", TITAN_NAMESPACE::JsonElement(m->settings->ApplyRigidInEvaluation()));
        SettingsJson.Insert("ApplyPerVertex", TITAN_NAMESPACE::JsonElement(m->settings->ApplyPerVertexDeltaInEvaluation()));
        SettingsJson.Insert("DmtSymmetry", TITAN_NAMESPACE::JsonElement(m->settings->DmtWithSymmetry()));

        StateJson.Insert("Settings", std::move(SettingsJson));

        OutArchive = TITAN_NAMESPACE::WriteJson(StateJson, -1);

        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to serialize state: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::Deserialize(const std::string& InArchive)
{
    try
    {
        TITAN_RESET_ERROR;
        if (InArchive.empty())
        {
            return false;
        }

        auto StateJson = TITAN_NAMESPACE::ReadJson(InArchive);

        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);
        auto newDmtLandmarkData = std::make_shared<DmtLandmarkData>(*m->dmtLandmarkData);

        int Version = 0;

        if (StateJson.Contains("Version"))
        {
            Version = StateJson["Version"].template Get<int>();
        }
        else
        {
            return false;
        }

        if (Version != 1)
        {
            return false;
        }

        Eigen::VectorXf PcaWeights;
        if (StateJson.Contains("PcaWeights"))
        {
            io::FromJson(StateJson["PcaWeights"], PcaWeights);
        }
        else
        {
            return false;
        }
        newState->SetConcatenatedPatchPcaWeights(PcaWeights);

        if (StateJson.Contains("Patches"))
        {
            const TITAN_NAMESPACE::JsonElement& PatchesJson = StateJson["Patches"];
            for (auto&& [PatchName, PatchJsonData] : PatchesJson.Map())
            {
                int PatchId = std::stoi(PatchName);

                Eigen::Vector3f Position;
                Eigen::Vector3f Rotation;

                io::FromJson(PatchJsonData["Position"], Position);
                io::FromJson(PatchJsonData["Rotation"], Rotation);

                newState->SetPatchTranslation(PatchId, Position);
                newState->SetPatchRotationEulerDegrees(PatchId, Rotation);
            }
        }
        else
        {
            return false;
        }

        Eigen::VectorXi LandmarkIndicesEigen;
        if (StateJson.Contains("LandmarkIndices"))
        {
            io::FromJson(StateJson["LandmarkIndices"], LandmarkIndicesEigen);
        }
        else
        {
            return false;
        }

        std::vector<int> LandmarkIndices(LandmarkIndicesEigen.size());
        for (int i = 0; i < (int)LandmarkIndicesEigen.size(); ++i)
        {
            LandmarkIndices[i] = LandmarkIndicesEigen[i];
        }

        auto LocalSettings = m->settings->Clone();

        if (StateJson.Contains("Settings"))
        {
            auto ApplyRigidInEvaluation = StateJson["Settings"]["ApplyRigid"].Boolean();
            auto ApplyPerVertexDeltaInEvaluation = StateJson["Settings"]["ApplyRigid"].Boolean();
            auto DmtWithSymmetry = StateJson["Settings"]["ApplyRigid"].Boolean();

            LocalSettings->SetApplyPerVertexDeltaInEvaluation(ApplyPerVertexDeltaInEvaluation);
            LocalSettings->SetApplyRigidInEvaluation(ApplyRigidInEvaluation);
            LocalSettings->SetDmtWithSymmetry(DmtWithSymmetry);
        }

        m->settings = LocalSettings;

        if (StateJson.Contains("VertexDelta"))
        {
            Eigen::Matrix3Xf VertexDelta;
            io::FromJson(StateJson["VertexDelta"], VertexDelta);

            m->vertexDelta = std::make_shared<Eigen::Matrix3Xf>(VertexDelta);
        }
        else{
            m->vertexDelta.reset();
        }

        if (StateJson.Contains("Rigid"))
        {
            Eigen::Matrix4f Rigid;
            float scale = StateJson["Scale"].template Get<float>();
            io::FromJson(StateJson["Rigid"], Rigid);

            Affine<float,3,3> Transform(Rigid);

            std::pair<float, Affine<float,3,3>> RigidAndScale = {scale, Transform};

            m->alignmentToTarget = std::make_shared<std::pair<float, Affine<float,3,3>>>(RigidAndScale);
        }

        newDmtLandmarkData->vertexIndices = LandmarkIndices;
        newDmtLandmarkData->symmetries = GetSymmetricIndices(newDmtLandmarkData->vertexIndices, m->mhcApi->m->symmetries);
        m->state = newState;

        m->dmtLandmarkData = newDmtLandmarkData;
        auto newDmtModel = std::make_shared<DmtModel<float>>(m->mhcApi->m->patchBlendModel,
                                                                        newDmtLandmarkData->vertexIndices,
                                                                        m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first,
                                                                        m->settings->m->dmtSettings.singleRegionPerLandmark,
                                                                        m->settings->m->dmtSettings.dmtRegularization,
                                                                        m->mhcApi->m->threadPool);
        m->dmtModel = newDmtModel;
        m->mhcApi->m->InverseDmt(*this);

        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to de-serialize state: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::Randomize(float magnitude)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);

        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_real_distribution<> dis(-magnitude, magnitude);
        for (int r = 0; r < newState->NumPatches(); ++r)
        {
            newState->SetPatchRotationEulerDegrees(r, Eigen::Vector3f((float)dis(gen), (float)dis(gen), (float)dis(gen)) / 10.0f);
            newState->SetPatchTranslation(r,
                                          m->mhcApi->m->patchBlendModel->PatchCenterOfGravity(r) + Eigen::Vector3f((float)dis(gen), (float)dis(gen), (float)dis(
                                                                                                                       gen)) / 10.0f);
            auto weights = newState->PatchPcaWeights(r);
            for (int i = 0; i < weights.size(); ++i)
            {
                weights[i] = (float)dis(gen);
            }
            newState->SetPatchPcaWeights(r, weights);
        }

        m->state = newState;
        m->vertexDelta.reset();
        m->mhcApi->m->InverseDmt(*this);
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to randomize state: {}", e.what());
    }
}

const std::shared_ptr<const MetaHumanCreatorAPI::Settings> &MetaHumanCreatorAPI::State::GetSettings() const
{
    return m->settings;
}

void MetaHumanCreatorAPI::State::SetSettings(const std::shared_ptr<MetaHumanCreatorAPI::Settings>& settings)
{
    m->settings = settings;
}


bool MetaHumanCreatorAPI::State::ResetNeckExclusionMask()
{
    try
    {
        TITAN_RESET_ERROR;
        m->mhcApi->m->neckMask = VertexWeights<float>(m->mhcApi->m->neckMask.NumVertices(), 1);

        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to reset neck exclusion mask: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::SelectPreset(const std::string& presetName, int type, int region)
{
    try
    {
        TITAN_RESET_ERROR;
        auto it = m->mhcApi->m->presets.find(presetName);
        if (it == m->mhcApi->m->presets.end())
        {
            return false;
        }
        else
        {
            auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);
            auto presetState = it->second;

            if (type <0 || type > 2)
            {
                return false;
            }

            auto updateNewState = [&](int presetType, int regionId) {
                    if (presetType == 0)
                    {
                        newState->SetPatchRotation(regionId, presetState.PatchRotation(regionId));
                        newState->SetPatchTranslation(regionId, presetState.PatchTranslation(regionId));
                        newState->SetPatchScale(regionId, presetState.PatchScale(regionId));
                        newState->SetPatchPcaWeights(regionId, presetState.PatchPcaWeights(regionId));
                    }
                    else if (presetType == 1)
                    {
                        newState->SetPatchRotation(regionId, presetState.PatchRotation(regionId));
                        newState->SetPatchTranslation(regionId, presetState.PatchTranslation(regionId));
                        newState->SetPatchScale(regionId, presetState.PatchScale(regionId));
                    }
                    else if (presetType == 2)
                    {
                        newState->SetPatchPcaWeights(regionId, presetState.PatchPcaWeights(regionId));
                    }
                    else
                    {
                        return;
                    }
                };

            if (region >= newState->NumPatches())
            {
                for (int r = 0; r < newState->NumPatches(); ++r)
                {
                    updateNewState(type, r);
                }
            }
            else
            {
                updateNewState(type, region);
            }

            m->state = newState;
            m->vertexDelta.reset();
            m->mhcApi->m->InverseDmt(*this);
        }
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to select preset: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::TranslateGizmo(int GizmoIndex, const float DeltaXYZ[3])
{
    try
    {
        TITAN_RESET_ERROR;
        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);

        Eigen::Vector3f pos = newState->PatchTranslation(GizmoIndex);
        pos[0] += DeltaXYZ[0];
        pos[1] += DeltaXYZ[1];
        pos[2] += DeltaXYZ[2];
        newState->SetPatchTranslation(GizmoIndex, pos);
        newState->SymmetricRegionCopy(m->dmtGizmoData->symmetries, GizmoIndex, /*includingPcaWeights=*/false);

        m->state = newState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to translate gizmo: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::RotateGizmo(int GizmoIndex, const float DeltaEulers[3])
{
    try
    {
        TITAN_RESET_ERROR;
        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);

        Eigen::Vector3f eulDeg = newState->PatchRotationEulerDegrees(GizmoIndex);
        eulDeg[0] += DeltaEulers[0];
        eulDeg[1] += DeltaEulers[1];
        eulDeg[2] += DeltaEulers[2];
        newState->SetPatchRotationEulerDegrees(GizmoIndex, eulDeg);
        newState->SymmetricRegionCopy(m->dmtGizmoData->symmetries, GizmoIndex, /*includingPcaWeights=*/false);

        m->state = newState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to rotate gizmo: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::ScaleGizmo(int GizmoIndex, float scale)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);
        newState->SetPatchScale(GizmoIndex, scale);
        if (m->settings->DmtWithSymmetry())
        {
            newState->SymmetricRegionCopy(m->dmtGizmoData->symmetries, GizmoIndex, /*includingPcaWeights=*/false);
        }
        m->state = newState;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to scale gizmo: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::TranslateLandmark(int LandmarkIndex, const float DeltaXYZ[3])
{
    try
    {
        TITAN_RESET_ERROR;
        auto newState = std::make_shared<PatchBlendModel<float>::State>(*m->state);
        auto newDmtLandmarkData = std::make_shared<DmtLandmarkData>(*m->dmtLandmarkData);

        const Eigen::Vector3f delta = Eigen::Map<const Eigen::Vector3f>(DeltaXYZ);
        {
            // given that dmt landmarks are in canonical space, the rotation and scale of the region is compensated for
            const int vID = newDmtLandmarkData->vertexIndices[LandmarkIndex] + m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first;
#ifdef _MSC_VER
// disabling warning about padded std::pair<Eigen::Quaternion<float,0,T> structure
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
            const auto [rotation, scale] = m->mhcApi->m->patchBlendModel->EstimateRotationAndScale(vID, *m->state);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
            const Eigen::Vector3f transformCompensatedDelta = rotation.inverse().toRotationMatrix() * delta * scale;
            newDmtLandmarkData->landmarkPositions.col(LandmarkIndex) += transformCompensatedDelta;
        }
        if (m->settings->m->dmtSettings.symmetricDmt && (newDmtLandmarkData->GetSymmetricIndex(LandmarkIndex) >= 0))
        {
            // for symmetric modeling apply the inverse to the symmetric region
            Eigen::Vector3f symmetricDelta(-delta[0], delta[1], delta[2]);
            const int symmetricLandmarkIndex = newDmtLandmarkData->GetSymmetricIndex(LandmarkIndex);
            const int vID = newDmtLandmarkData->vertexIndices[symmetricLandmarkIndex] + m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first;
            const auto [rotation, scale] = m->mhcApi->m->patchBlendModel->EstimateRotationAndScale(vID, *m->state);
            const Eigen::Vector3f transformCompensatedDelta = rotation.inverse().toRotationMatrix() * symmetricDelta * scale;
            newDmtLandmarkData->landmarkPositions.col(symmetricLandmarkIndex) += transformCompensatedDelta;
        }

        auto newParameters = m->dmtModel->ForwardDmt(newDmtLandmarkData->landmarkPositions);
        if (m->inverseDmtCoeffsDelta)
        {
            newParameters += *(m->inverseDmtCoeffsDelta);
        }
        newState->SetConcatenatedPatchPcaWeights(newParameters);

        m->state = newState;
        m->dmtLandmarkData = newDmtLandmarkData;
        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to translate landmark: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::HasLandmark(int VertexIndex) const
{
    return TITAN_NAMESPACE::GetItemIndex<int>(m->dmtLandmarkData->vertexIndices, VertexIndex) >= 0;
}


bool MetaHumanCreatorAPI::State::AddLandmark(int VertexIndex)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newDmtLandmarkData = std::make_shared<DmtLandmarkData>(*m->dmtLandmarkData);

        if (TITAN_NAMESPACE::GetItemIndex<int>(m->dmtLandmarkData->vertexIndices, VertexIndex) >= 0)
        {
            return false;
        }

        newDmtLandmarkData->vertexIndices.push_back(VertexIndex);

        if ((m->mhcApi->m->symmetries.size() > 0) && (m->mhcApi->m->symmetries[VertexIndex] != VertexIndex))
        {
            newDmtLandmarkData->vertexIndices.push_back(m->mhcApi->m->symmetries[VertexIndex]);
        }
        newDmtLandmarkData->symmetries = GetSymmetricIndices(newDmtLandmarkData->vertexIndices, m->mhcApi->m->symmetries);
        m->dmtLandmarkData = newDmtLandmarkData;
        auto newDmtModel = std::make_shared<DmtModel<float>>(m->mhcApi->m->patchBlendModel,
                                                                        newDmtLandmarkData->vertexIndices,
                                                                        m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first,
                                                                        m->settings->m->dmtSettings.singleRegionPerLandmark,
                                                                        m->settings->m->dmtSettings.dmtRegularization,
                                                                        m->mhcApi->m->threadPool);
        m->dmtModel = newDmtModel;
        m->mhcApi->m->InverseDmt(*this);

        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to add landmark: {}", e.what());
    }
}

bool MetaHumanCreatorAPI::State::RemoveLandmark(int LandmarkIndex)
{
    try
    {
        TITAN_RESET_ERROR;
        auto newDmtLandmarkData = std::make_shared<DmtLandmarkData>(*m->dmtLandmarkData);

        std::vector<int> newIndices;
        const int symmetricIndex = m->dmtLandmarkData->GetSymmetricIndex(LandmarkIndex);
        for (int i = 0; i < (int)m->dmtLandmarkData->vertexIndices.size(); ++i)
        {
            if ((i != LandmarkIndex) && (i != symmetricIndex))
            {
                newIndices.push_back(m->dmtLandmarkData->vertexIndices[i]);
            }
        }
        newDmtLandmarkData->vertexIndices = newIndices;
        newDmtLandmarkData->symmetries = GetSymmetricIndices(newDmtLandmarkData->vertexIndices, m->mhcApi->m->symmetries);
        m->dmtLandmarkData = newDmtLandmarkData;
        auto newDmtModel = std::make_shared<DmtModel<float>>(m->mhcApi->m->patchBlendModel,
                                                                        newDmtLandmarkData->vertexIndices,
                                                                        m->mhcApi->m->patchBlendModelDataManipulator->GetRangeForMeshIndex(0).first,
                                                                        m->settings->m->dmtSettings.singleRegionPerLandmark,
                                                                        m->settings->m->dmtSettings.dmtRegularization,
                                                                        m->mhcApi->m->threadPool);
        m->dmtModel = newDmtModel;
        m->mhcApi->m->InverseDmt(*this);

        return true;
    }
    catch (const std::exception& e)
    {
        TITAN_HANDLE_EXCEPTION("failure to remove landmark: {}", e.what());
    }
}

MetaHumanCreatorAPI::Settings::Settings()
    : m(new Private())
{}

MetaHumanCreatorAPI::Settings::~Settings()
{
    delete m;
}

MetaHumanCreatorAPI::Settings::Settings(const Settings& other)
    : m(new Private(*other.m))
{}

std::shared_ptr<MetaHumanCreatorAPI::Settings> MetaHumanCreatorAPI::Settings::Clone() const
{
    try
    {
        TITAN_RESET_ERROR;
        return std::shared_ptr<MetaHumanCreatorAPI::Settings>(new MetaHumanCreatorAPI::Settings(*this));
    }
    catch (const std::exception& e)
    {
        TITAN_SET_ERROR(-1, TITAN_NAMESPACE::fmt::format("failure to clone settings: {}", e.what()).c_str());
        return nullptr;
    }
}

bool MetaHumanCreatorAPI::Settings::CalibrateExpressions() const
{
    return m->rigInterfaceSettings.applyCalibration;
}

void MetaHumanCreatorAPI::Settings::SetCalibrateExpressions(bool calibrateExpressions)
{
    m->rigInterfaceSettings.applyCalibration = calibrateExpressions;
}

bool MetaHumanCreatorAPI::Settings::ApplyRigidInEvaluation() const
{
    return m->evaluationSettings.applyRigid;
}

void MetaHumanCreatorAPI::Settings::SetApplyRigidInEvaluation(bool isEvaluationWithRigid)
{
    m->evaluationSettings.applyRigid = isEvaluationWithRigid;
}

bool MetaHumanCreatorAPI::Settings::ApplyPerVertexDeltaInEvaluation() const
{
    return m->evaluationSettings.applyDeltas;
}

void MetaHumanCreatorAPI::Settings::SetApplyPerVertexDeltaInEvaluation(bool isEvaluationWithPerVertex)
{
    m->evaluationSettings.applyDeltas = isEvaluationWithPerVertex;
}

bool MetaHumanCreatorAPI::Settings::DmtWithSymmetry() const
{
    return m->dmtSettings.symmetricDmt;
}

void MetaHumanCreatorAPI::Settings::SetDmtWithSymmetry(bool isDmtWithSymmetry)
{
    m->dmtSettings.symmetricDmt = isDmtWithSymmetry;
}

} // namespace TITAN_API_NAMESPACE
