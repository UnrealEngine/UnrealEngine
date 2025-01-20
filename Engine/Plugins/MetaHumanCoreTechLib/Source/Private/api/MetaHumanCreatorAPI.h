// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Defs.h"

#include <map>
#include <memory>
#include <stdint.h>
#include <string>
#include <vector>

namespace dna
{

class Reader;

} // namespace dna

namespace TITAN_API_NAMESPACE
{

class MetaHumanCreatorAPI : public std::enable_shared_from_this<MetaHumanCreatorAPI>
{
public:
    class State;
    class Settings;

public:
    ~MetaHumanCreatorAPI();
    MetaHumanCreatorAPI(MetaHumanCreatorAPI&&) = delete;
    MetaHumanCreatorAPI(const MetaHumanCreatorAPI&) = delete;
    MetaHumanCreatorAPI& operator=(MetaHumanCreatorAPI&&) = delete;
    MetaHumanCreatorAPI& operator=(const MetaHumanCreatorAPI&) = delete;

    static std::shared_ptr<const MetaHumanCreatorAPI> TITAN_API CreateMHCApi(dna::Reader* InDnaReader, const char* InMhcDataPath, int maxThreads = -1);

    void TITAN_API SetNumThreads(int numThreads);
    int TITAN_API GetNumThreads() const;

    std::shared_ptr<State> TITAN_API CreateState() const;

    const std::vector<int> TITAN_API& GetVertexSymmetries() const;

    int TITAN_API NumVertices() const;

    bool TITAN_API Evaluate(const State& State, float* OutVertices) const;

    bool TITAN_API GetVertex(const float* InVertices, int DNAMeshIndex, int DNAVertexIndex, float OutVertexXYZ[3]) const;

    std::vector<std::string> TITAN_API GetPresetNames() const;

private:
    MetaHumanCreatorAPI();

    struct Private;
    Private* m{};
};

class TITAN_API MetaHumanCreatorAPI::State
{
public:
    ~State();
    State(State&&) = delete;
    State& operator=(State&&) = delete;
    State& operator=(const State&) = delete;

    std::shared_ptr<State> Clone() const;

    int NumGizmos() const;
    bool EvaluateGizmos(const float* InVertices, float* OutGizmos) const;

    int NumLandmarks() const;
    bool EvaluateLandmarks(const float* InVertices, float* OutLandmarks) const;

    bool Reset();

    bool Randomize(float magnitude);

    bool SelectPreset(const std::string& PresetName, int Type, int Region);

    bool FitToTarget(const float* InVertices, int NumVertices);

    bool TranslateGizmo(int GizmoIndex, const float DeltaXYZ[3]);

    bool RotateGizmo(int GizmoIndex, const float DeltaEulers[3]);

    bool ScaleGizmo(int GizmoIndex, float scale);

    bool TranslateLandmark(int LandmarkIndex, const float DeltaXYZ[3]);

    bool AddLandmark(int VertexIndex);

    bool HasLandmark(int VertexIndex) const;

    bool RemoveLandmark(int LandmarkIndex);

    bool Serialize(std::string& OutArchive) const;

    bool Deserialize(const std::string& InArchive);

    const std::shared_ptr<const Settings>& GetSettings() const;

    void SetSettings(const std::shared_ptr<Settings>& settings);

    bool ResetNeckExclusionMask();

private:
    State();
    State(const State&);

    struct Private;
    Private* m{};

private:
    friend class MetaHumanCreatorAPI;
};

class TITAN_API MetaHumanCreatorAPI::Settings
{
public:
    Settings();
    ~Settings();
    Settings(Settings&&) = delete;
    Settings& operator=(Settings&&) = delete;
    Settings& operator=(const Settings&) = delete;

    std::shared_ptr<Settings> Clone() const;

    bool CalibrateExpressions() const;

    void SetCalibrateExpressions(bool calibrateExpressions);

    bool ApplyRigidInEvaluation() const;

    void SetApplyRigidInEvaluation(bool isEvaluationWithRigid);

    bool ApplyPerVertexDeltaInEvaluation() const;

    void SetApplyPerVertexDeltaInEvaluation(bool isEvaluationWithPerVertex);

    bool DmtWithSymmetry() const;

    void SetDmtWithSymmetry(bool isDmtWithSymmetry);

private:

    Settings(const Settings&);

    struct Private;
    Private* m{};

private:
    friend class MetaHumanCreatorAPI;
};

} // namespace TITAN_API_NAMESPACE
