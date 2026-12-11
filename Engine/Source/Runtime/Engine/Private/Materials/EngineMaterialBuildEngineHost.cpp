// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "Editor/IEditorEngineProvider.h"
#include "Editor/IEditorMaterialGraphProvider.h"
#include "EditorSupportDelegates.h"
#include "EngineModule.h"
#include "Materials/IMaterialBuildEngineHost.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorBridge.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialUpdateContext.h"
#include "RendererInterface.h"

namespace UE::Materials::Private
{

/** Gives the material build the worlds, the material editors and the renderer. Installed at static initialization, so it is in place before any material loads. */
class FEngineMaterialBuildEngineHost final : public IMaterialBuildEngineHost
{
public:
	FEngineMaterialBuildEngineHost()
	{
		UE::MaterialBuild::SetEngineHost(this);
	}

	virtual FMaterialUpdateContext* BeginMaterialUpdate(uint32 Options, EShaderPlatform ShaderPlatform) override
	{
		return new FMaterialUpdateContext(Options, ShaderPlatform);
	}

	virtual void EndMaterialUpdate(FMaterialUpdateContext& Context) override
	{
		delete &Context;
	}

	virtual void AddMaterialToUpdate(FMaterialUpdateContext& Context, UMaterial& Material) override
	{
		Context.AddMaterial(&Material);
	}

	virtual void AddMaterialInstanceToUpdate(FMaterialUpdateContext& Context, UMaterialInstance& Instance) override
	{
		Context.AddMaterialInstance(&Instance);
	}

	virtual bool IsPlayingSessionInEditor() const override
	{
		const IEditorEngineProvider* EditorEngine = GetEditorEngineProvider();
		return EditorEngine && EditorEngine->IsPlayingSessionInEditor();
	}

	virtual void ModifyMaterialGraph(UMaterial& Material) override
	{
		GEditorMaterialGraphProvider->ModifyMaterialGraph(&Material);
	}

	virtual void RebuildMaterialGraph(UMaterial& Material) override
	{
		GEditorMaterialGraphProvider->RebuildMaterialGraph(&Material);
	}

	virtual void MarkMaterialGraphPackageDirty(UMaterial& Material) override
	{
		GEditorMaterialGraphProvider->MarkMaterialGraphPackageDirty(&Material);
	}

	virtual void InitExpressions(UMaterial& Material) override
	{
		if (FMaterialEditorBridge::InitExpressions)
		{
			FMaterialEditorBridge::InitExpressions(&Material);
		}
	}

	virtual void RebuildMaterialInstanceEditors(UMaterial* BaseMaterial) override
	{
		if (FMaterialEditorBridge::RebuildMaterialInstanceEditors)
		{
			FMaterialEditorBridge::RebuildMaterialInstanceEditors(BaseMaterial);
		}
	}

	virtual bool CanGetReachableMaterialParameters() const override
	{
		return !!FMaterialEditorBridge::GetReachableMaterialParameters;
	}

	virtual void GetReachableMaterialParameters(const UMaterial* BaseMaterial, UMaterialInstance& Instance, TArray<FMaterialParameterInfo>& OutParameters) override
	{
		FMaterialEditorBridge::GetReachableMaterialParameters(BaseMaterial, &Instance, OutParameters);
	}

	virtual void OnMaterialUsageFlagsChanged(UMaterial& Material, int32 Usage) override
	{
		FEditorSupportDelegates::MaterialUsageFlagsChanged.Broadcast(&Material, Usage);
	}

	virtual TOptional<bool> IsUserModulePackage(const UPackage* Package) const override
	{
		if (FEditorSupportDelegates::IsUserModulePackage.IsBound())
		{
			return FEditorSupportDelegates::IsUserModulePackage.Execute(Package);
		}
		return {};
	}

	virtual void FlushVirtualTextureCache() override
	{
		GetRendererModule().FlushVirtualTextureCache();
	}

	virtual bool HasMaterialOutputExpression(const UMaterial& Material, EMaterialOutputExpression Output) const override
	{
		const FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
		switch (Output)
		{
		case EMaterialOutputExpression::SingleLayerWater:
			return BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSingleLayerWaterMaterialOutput>();
		case EMaterialOutputExpression::ThinTranslucent:
			return BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionThinTranslucentMaterialOutput>();
		case EMaterialOutputExpression::AbsorptionMedium:
			return BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionAbsorptionMediumMaterialOutput>();
		}
		checkNoEntry();
		return false;
	}
};

static FEngineMaterialBuildEngineHost GEngineMaterialBuildEngineHost;

} // namespace UE::Materials::Private

#endif // WITH_EDITOR
