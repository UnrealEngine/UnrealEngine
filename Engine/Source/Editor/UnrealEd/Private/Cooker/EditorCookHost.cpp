// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/EditorCookHost.h"

#include "AssetCompilingManager.h"
#include "ShaderCompiler.h"
#include "Templates/Function.h"
#include "TickableEditorObject.h"

namespace UE::Cook
{

void FEditorCookHost::SkipShaderCompilation(bool bSkip)
{
	GShaderCompilingManager->SkipShaderCompilation(bSkip);
}

void FEditorCookHost::SetAllowForIncompleteShaderMaps(bool bAllow)
{
	GShaderCompilingManager->SetAllowForIncompleteShaderMaps(bAllow);
}

bool FEditorCookHost::IsCompilingShaders() const
{
	return GShaderCompilingManager->IsCompiling();
}

int32 FEditorCookHost::GetNumRemainingShaderJobs() const
{
	return GShaderCompilingManager->GetNumRemainingJobs();
}

void FEditorCookHost::ProcessAsyncShaderResults(float TimeSlice)
{
	GShaderCompilingManager->ProcessAsyncResults(TimeSlice, false /* bBlockOnGlobalShaderCompletion */);
}

void FEditorCookHost::OnMachineResourcesChanged(int32 NumCores, int32 NumCoresIncludingHyperthreads)
{
	GShaderCompilingManager->OnMachineResourcesChanged(NumCores, NumCoresIncludingHyperthreads);
}

void FEditorCookHost::ProcessAsyncAssetTasks(TFunctionRef<void(UPackage*, bool)> PackageScope)
{
	FAssetCompilingManager& Manager = FAssetCompilingManager::Get();
	FDelegateHandle Handle = Manager.OnPackageScopeEvent().AddLambda(PackageScope);
	Manager.ProcessAsyncTasks(true);
	Manager.OnPackageScopeEvent().Remove(Handle);
}

void FEditorCookHost::TickCookObjects(float DeltaSeconds, bool bCookComplete)
{
	FTickableCookObject::TickObjects(DeltaSeconds, bCookComplete);
}

} // namespace UE::Cook
