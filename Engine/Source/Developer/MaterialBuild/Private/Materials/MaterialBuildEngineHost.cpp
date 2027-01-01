// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/IMaterialBuildEngineHost.h"

#include "Materials/Material.h"
#include "Materials/MaterialBuildLoadFixups.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialEditorEvents.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialUpdateScope.h"
#include "UObject/UE5MainStreamObjectVersion.h"

#if WITH_EDITOR
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/VolumeTexture.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/MaterialAttributeDefinitions.h"
#include "Materials/MaterialBuildEngineHostPrivate.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/Translation/MaterialTranslator.h"
#include "RenderUtils.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace UE::MaterialBuild
{

class FNoMaterialBuildEngineHost final : public IMaterialBuildEngineHost
{
public:
	virtual FMaterialUpdateContext* BeginMaterialUpdate(uint32, EShaderPlatform) override { return nullptr; }
	virtual void EndMaterialUpdate(FMaterialUpdateContext&) override {}
	virtual void AddMaterialToUpdate(FMaterialUpdateContext&, UMaterial&) override {}
	virtual void AddMaterialInstanceToUpdate(FMaterialUpdateContext&, UMaterialInstance&) override {}
	virtual bool IsPlayingSessionInEditor() const override { return false; }
	virtual void ModifyMaterialGraph(UMaterial&) override {}
	virtual void RebuildMaterialGraph(UMaterial&) override {}
	virtual void MarkMaterialGraphPackageDirty(UMaterial&) override {}
	virtual void InitExpressions(UMaterial&) override {}
	virtual void RebuildMaterialInstanceEditors(UMaterial*) override {}
	virtual bool CanGetReachableMaterialParameters() const override { return false; }
	virtual void GetReachableMaterialParameters(const UMaterial*, UMaterialInstance&, TArray<FMaterialParameterInfo>&) override {}
	virtual void OnMaterialUsageFlagsChanged(UMaterial&, int32) override {}
	virtual TOptional<bool> IsUserModulePackage(const UPackage*) const override { return {}; }
	virtual void FlushVirtualTextureCache() override {}
	virtual void PublishToRenderState(TArrayView<UMaterialInterface*>) override {}
	virtual void RedrawViewports() override {}
	virtual void OnMaterialAggregateCycleCleared(const UMaterialAggregate&, FName) override {}
	virtual void OnMeshPaintDefaultTextureCleared(const UMaterialExpressionTextureBase&) override {}
	virtual void OnNumericParameterDefaultChanged(UMaterialExpression&, EMaterialParameterType, FName, const UE::Shader::FValue&) override {}
	virtual void ReconstructExpressionGraphNode(UMaterialExpression&) override {}
	virtual void RecreateExpressionGraphNode(UMaterialExpression&) override {}
	virtual void RemapExpressionGraphPins(UMaterialExpression&, TConstArrayView<int32>, bool, bool) override {}
	virtual void RenameCompositeGraph(UMaterialExpression&, const FString&) override {}
	virtual void EditExpressionGraphNodes(UMaterial&, TConstArrayView<UMaterialExpression*>, TFunctionRef<void()>) override {}
	virtual void RefreshExpressionPropertyPin(UMaterialExpression&, FName) override {}
	virtual void RefreshExpressionGraphNode(UMaterialExpression&) override {}
	virtual void ForcePropertyWindowRebuild(UObject&) override {}
	virtual bool IsMaterialCacheExpressionNonUVDerived(const UMaterialExpression&, uint64&) const override { return false; }

	virtual UTexture* GetDefaultTexture() const override { return nullptr; }

	// Null until LoadMaterialExpressionDefaultTextures runs: the class default objects are built before content can load.
	virtual UTexture* GetMaterialExpressionDefaultTexture(EMaterialExpressionDefaultTexture Kind) override
	{
		if (Kind == EMaterialExpressionDefaultTexture::VolumeTexture)
		{
			return DefaultVolumeTexture;
		}
		if (Kind == EMaterialExpressionDefaultTexture::TextureCube)
		{
			return DefaultTextureCube;
		}
		return DefaultTexture2D;
	}

	virtual void LoadMaterialExpressionDefaultTextures() override
	{
		if (DefaultTexture2D && DefaultTextureCube && DefaultVolumeTexture)
		{
			return;
		}
		LoadRooted(DefaultTexture2D, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
		LoadRooted(DefaultTextureCube, TEXT("/Engine/EngineResources/DefaultTextureCube.DefaultTextureCube"));
		LoadRooted(DefaultVolumeTexture, TEXT("/Engine/EngineResources/DefaultVolumeTexture.DefaultVolumeTexture"));

		// The class default objects get the texture a new expression's constructor sets, as with Engine, so that saves leave
		// out the same textures. This covers the classes registered by now. A class registered later, or whose default object
		// is built later, gets the texture from its constructor. Deprecated classes are not constructed.
		TArray<UClass*> Classes;
		GetDerivedClasses(UMaterialExpressionTextureBase::StaticClass(), Classes);
		for (UClass* Class : Classes)
		{
			UMaterialExpressionTextureBase* DefaultObject = Cast<UMaterialExpressionTextureBase>(Class->GetDefaultObject(false));
			if (!DefaultObject || DefaultObject->Texture || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
			{
				continue;
			}
			UMaterialExpressionTextureBase* Constructed = NewObject<UMaterialExpressionTextureBase>(GetTransientPackage(), Class, NAME_None, RF_Transient);
			DefaultObject->Texture = Constructed->Texture;
		}
	}

	// Like the legacy translator, reports the error on the material, and in Params' error list when it has its own.
	virtual bool TranslateMaterialToHLSLLegacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput&, TRefCountPtr<FSharedShaderCompilerEnvironment>&, bool& bOutWasCacheHit) override
	{
		static const FString Error = TEXT("The legacy material translator is not available: the material must use the MIR translator.");
		Params.Material->GetCompileErrorsMutable().Add(Error);
		if (Params.OutCompileErrors && Params.OutCompileErrors != &Params.Material->GetCompileErrorsMutable())
		{
			Params.OutCompileErrors->Add(Error);
		}
		bOutWasCacheHit = false;
		return false;
	}

	virtual void ReorderMaterialAttributeInputs(UMaterial& Material) override { UE::MaterialBuild::ReorderMaterialAttributeInputs(Material); }

	// Without Engine there is no Substrate conversion, so a material that needs one is an error: it would cook wrong.
	virtual void ApplyPostPropagateFixups(UMaterial& Material) override
	{
		const FString Error = Private::GetMissingSubstrateStepsError(Material);
		if (!Error.IsEmpty())
		{
			UE_LOGF(LogMaterial, Error, "%ls: %ls", *Material.GetPathName(), *Error);
		}

		Material.GetPartial<FMaterialEditorEvents>().UpdateUsedWithVolumetricCloud(Material.GetLinkerCustomVersion(FUE5MainStreamObjectVersion::GUID),
			[&Material](TFunctionRef<bool(UMaterialExpression*)> Predicate)
			{
				Material.GetPartial<FMaterialBuildData>().ForEachExpressionInMaterialAndFunctions(Predicate);
			});
	}
	virtual bool FixFeatureLevelNodesForSM6(TConstArrayView<TObjectPtr<UMaterialExpression>> Expressions) override { return UE::MaterialBuild::FixFeatureLevelNodesForSM6(Expressions); }

	// Refraction comes from the refraction input or from Make and Set Material Attributes nodes in the material and the functions,
	// layers and blends it uses.
	virtual bool IsRefractionPinPluggedIn(UMaterial& Material) override
	{
		const UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
		if (!EditorOnly)
		{
			return false;
		}
		if (UE::MaterialBuild::IsRefractionPinPluggedIn(*EditorOnly, [&Material](TFunctionRef<bool(UMaterialExpression*)> Predicate)
			{
				Material.GetPartial<FMaterialBuildData>().ForEachExpressionInMaterialAndFunctions(Predicate);
			}))
		{
			return true;
		}

		// Like Engine, take any Set Material Attributes node with a refraction pin, without checking that the node is connected.
		bool bSetsRefraction = false;
		if (EditorOnly->MaterialAttributes.Expression)
		{
			const FGuid RefractionID = FMaterialAttributeDefinitions::GetID(MP_Refraction);
			Material.GetPartial<FMaterialBuildData>().ForEachExpressionInMaterialAndFunctions([&bSetsRefraction, &RefractionID](UMaterialExpression* Expression)
			{
				const UMaterialExpressionSetMaterialAttributes* SetAttributes = Cast<UMaterialExpressionSetMaterialAttributes>(Expression);
				bSetsRefraction = SetAttributes && SetAttributes->AttributeSetTypes.Contains(RefractionID);
				return !bSetsRefraction;
			});
		}
		return bSetsRefraction;
	}

	virtual void UpdateSubstratePropertyConnectedMask(UMaterialEditorOnlyData&, FMaterialCachedExpressionData&) override {}

private:
	// Loads Texture if it isn't loaded yet, and roots it.
	template <typename TextureType>
	static void LoadRooted(TextureType*& Texture, const TCHAR* Path)
	{
		if (!Texture)
		{
			Texture = LoadObject<TextureType>(nullptr, Path);
			if (Texture)
			{
				Texture->AddToRoot();
			}
			else
			{
				UE_LOGF(LogMaterial, Warning, "Failed to load the default texture '%ls' of texture expressions: they start without a texture.", Path);
			}
		}
	}

	// Rooted, so the garbage collector keeps them.
	UTexture2D* DefaultTexture2D = nullptr;
	UTextureCube* DefaultTextureCube = nullptr;
	UVolumeTexture* DefaultVolumeTexture = nullptr;
};

// Constant-initialized, so a host installed during another module's static initialization is kept.
static IMaterialBuildEngineHost* GEngineHost = nullptr;

IMaterialBuildEngineHost& GetEngineHost()
{
	if (GEngineHost)
	{
		return *GEngineHost;
	}
	static FNoMaterialBuildEngineHost NoEngineHost;
	return NoEngineHost;
}

void SetEngineHost(IMaterialBuildEngineHost* Host)
{
	GEngineHost = Host;
}

bool Private::HasEngineHost()
{
	return GEngineHost != nullptr;
}

FString Private::GetMissingSubstrateStepsError(const UMaterial& Material)
{
	const UMaterialEditorOnlyData* EditorOnly = Material.GetEditorOnlyData();
	if (!Substrate::IsSubstrateEnabled() || !EditorOnly)
	{
		return FString();
	}
	if (EditorOnly->FrontMaterial.IsConnected())
	{
		return TEXT("The material uses the Front Material input. Engine derives its settings from the Substrate graph, so a process without Engine can't build it.");
	}
	const FMaterialBuildData& BuildData = Material.GetPartial<FMaterialBuildData>();
	// Engine collects the shading models again on load, so the saved ones can be older than a function or layer the material uses.
	if (Material.IsShadingModelFromMaterialExpression() && (Material.MaterialDomain == MD_Surface || Material.MaterialDomain == MD_Volume))
	{
		FMaterialShadingModelField GraphShadingModels;
		BuildData.ForEachExpressionInMaterialAndFunctions([&GraphShadingModels](UMaterialExpression* Expression)
		{
			const UMaterialExpressionShadingModel* ShadingModel = Cast<UMaterialExpressionShadingModel>(Expression);
			if (ShadingModel && ShadingModel->ShadingModel < MSM_NUM)
			{
				GraphShadingModels.AddShadingModel(ShadingModel->ShadingModel);
			}
			return true;
		});
		// Like Engine, a graph without a shading model is default lit.
		if (!GraphShadingModels.IsValid())
		{
			GraphShadingModels.AddShadingModel(MSM_DefaultLit);
		}
		if (GraphShadingModels != Material.GetShadingModels())
		{
			return TEXT("The material was saved with other shading models than its graph has now, and Engine updates them on load. Load and save the material in the editor to build it in a process without Engine.");
		}
	}
	if (Material.GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AddMaterialSubstrateSubsurfaceType)
	{
		return FString();
	}
	if (!BuildData.HasAnyExpressionsInMaterialAndFunctionsOfType<UMaterialExpressionSubstrateSlabBSDF>())
	{
		return FString();
	}
	return TEXT("The material has a Substrate slab saved before slabs had a subsurface type, which Engine converts on load. Load and save the material in the editor to build it in a process without Engine.");
}

} // namespace UE::MaterialBuild

FMaterialUpdateScope::FMaterialUpdateScope(uint32 Options)
	: FMaterialUpdateScope(Options, GMaxRHIShaderPlatform)
{
}

FMaterialUpdateScope::FMaterialUpdateScope(uint32 Options, EShaderPlatform ShaderPlatform)
	: Host(UE::MaterialBuild::GetEngineHost())
	, Context(Host.BeginMaterialUpdate(Options, ShaderPlatform))
{
}

FMaterialUpdateScope::~FMaterialUpdateScope()
{
	if (Context)
	{
		Host.EndMaterialUpdate(*Context);
	}
}

void FMaterialUpdateScope::AddMaterial(UMaterial* Material)
{
	if (Context)
	{
		Host.AddMaterialToUpdate(*Context, *Material);
	}
}

void FMaterialUpdateScope::AddMaterialInstance(UMaterialInstance* Instance)
{
	if (Context)
	{
		Host.AddMaterialInstanceToUpdate(*Context, *Instance);
	}
}

#endif // WITH_EDITOR
