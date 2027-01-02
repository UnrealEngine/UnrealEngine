// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Brings the project settings that skeletal mesh loads and builds read to a cook process that links RenderCooker without Engine
// (Engine has its own).

#include "SkeletalMeshCookSettings.h"

#if !WITH_ENGINE && WITH_EDITOR

#include "CoreGlobals.h"
#include "Engine/SkeletalMeshMinLODSettings.h"
#include "MainLoop.h"
#include "MainLoopContext.h"
#include "MainLoopStepIds.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Optional.h"
#include "Misc/StringOutputDevice.h"
#include "RenderAssetsLogs.h"
#include "RenderCooker/SkeletalMeshCookStepIds.h"
#include "SkeletalMeshProjectSettings.h"
#include "UObject/Class.h"

namespace UE::Cook
{

// Reads a struct the way the config of a class is read.
template <typename StructType>
static void ReadRendererSetting(const FString& EngineIni, const TCHAR* Name, StructType& InOutValue)
{
	FString Text;
	if (!GConfig->GetString(TEXT("/Script/Engine.RendererSettings"), Name, Text, EngineIni))
	{
		return;
	}

	StructType Value = InOutValue;
	FStringOutputDevice Errors;
	UScriptStruct* Struct = StructType::StaticStruct();
	if (Struct->ImportText(*Text, &Value, nullptr, PPF_None, &Errors, Struct->GetName()) && Errors.IsEmpty())
	{
		InOutValue = MoveTemp(Value);
	}
	else
	{
		UE_LOGF(LogSkeletalMesh, Error, "The project's renderer setting %ls can't be read from '%ls', so skeletal meshes would be cooked with its default. %ls", Name, *Text, *Errors);
	}
}

void FSkeletalMeshCookSettings::Read(const FString& EngineIni)
{
	ReadRendererSetting(EngineIni, TEXT("DefaultBoneInfluenceLimit"), DefaultBoneInfluenceLimit);
	ReadRendererSetting(EngineIni, TEXT("MaxSkinBones"), MaxSkinBones);
	ReadRendererSetting(EngineIni, TEXT("bStreamSkeletalMeshLODs"), bStreamSkeletalMeshLODs);
	ReadRendererSetting(EngineIni, TEXT("bDiscardSkeletalMeshOptionalLODs"), bDiscardSkeletalMeshOptionalLODs);
	GConfig->GetBool(TEXT("/Script/Engine.Engine"), TEXT("UseSkeletalMeshMinLODPerQualityLevels"), bMinLODPerQualityLevels, EngineIni);
}

// Supplies the settings of the process while it lives.
class FSkeletalMeshCookSettingsRegistration
{
public:
	FSkeletalMeshCookSettingsRegistration()
	{
		Settings.Read(GEngineIni);
		RegisteredSettings = &Settings;
		FSkeletalMeshProjectSettings::SetProjectSettings([]() -> FSkeletalMeshProjectSettings::FValues
		{
			return { RegisteredSettings->DefaultBoneInfluenceLimit, RegisteredSettings->MaxSkinBones, RegisteredSettings->bStreamSkeletalMeshLODs, RegisteredSettings->bDiscardSkeletalMeshOptionalLODs };
		});
		UE::SkeletalMesh::FSkeletalMeshMinLODSettings::SetPerQualityLevelSetting(&Settings.bMinLODPerQualityLevels);
	}

	~FSkeletalMeshCookSettingsRegistration()
	{
		UE::SkeletalMesh::FSkeletalMeshMinLODSettings::ClearPerQualityLevelSetting(&Settings.bMinLODPerQualityLevels);
		FSkeletalMeshProjectSettings::SetProjectSettings(nullptr);
		RegisteredSettings = nullptr;
	}

	UE_NONCOPYABLE(FSkeletalMeshCookSettingsRegistration);

private:
	static inline const FSkeletalMeshCookSettings* RegisteredSettings = nullptr;

	FSkeletalMeshCookSettings Settings;
};

static void AddSkeletalMeshSettings(MainLoop::FContext& Context)
{
	Context.Add<TOptional<FSkeletalMeshCookSettingsRegistration>>(Steps::SkeletalMeshSettings).Emplace();
}

// The context destroys its objects after every exit step, when the modules that hold the pointers may be gone. No mesh may still
// build: a build reads the settings without a lock.
static void ClearSkeletalMeshSettings(MainLoop::FContext& Context)
{
	if (TOptional<FSkeletalMeshCookSettingsRegistration>* Settings = Context.Find<TOptional<FSkeletalMeshCookSettingsRegistration>>(Steps::SkeletalMeshSettings))
	{
		Settings->Reset();
	}
}

static MainLoop::FAutoStep GAddSkeletalMeshSettings({
	.Id = Steps::SkeletalMeshSettings,
	.Function = AddSkeletalMeshSettings,
	.Requires = { MainLoop::Steps::CoreUObject },
	.After = { MainLoop::Steps::UObjectRegistration, MainLoop::Steps::PluginsConfigure, MainLoop::Steps::ConsoleVariables },
}, nullptr);

static MainLoop::FAutoStep GClearSkeletalMeshSettings({
	.Id = Steps::SkeletalMeshSettings,
	.Phase = MainLoop::EPhase::Exit,
	.Function = ClearSkeletalMeshSettings,
	.Before = { MainLoop::Steps::Modules },
}, nullptr);

} // namespace UE::Cook

#endif // !WITH_ENGINE && WITH_EDITOR
