// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialEditorSubsystem.h"

#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MaterialEvaluation.h"
#include "MaterialShaderQuery.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "RHIGlobals.h"
#include "Shader.h"
#include "VertexFactory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialEditorSubsystem)

namespace UE::MaterialEditor::SubsystemImpl
{
	// Raises, and returns false, unless Material is set and this editor can compile materials.
	bool RequireMaterialAndRenderer(const UMaterialInterface* Material)
	{
		if (!Material)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Material must not be null."));
			return false;
		}
		if (!FApp::CanEverRender())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Cannot compile material '%s': this editor has no renderer, so materials can't be compiled. Run without -nullrhi, or pass -AllowCommandletRendering to a commandlet."), *Material->GetPathName()));
			return false;
		}
		return true;
	}

	// Raises, and returns false, unless the evaluation arguments every evaluate call takes are usable: an .exr path, an
	// evaluable domain, a size in range, and override names that are non-static parameters of Material.
	bool CheckEvaluationArguments(UMaterialInterface* Material, const FString& OutPath, int32 Size, const FMaterialParameterOverrides& Parameters, EMaterialEvaluationView View)
	{
		// The image format follows the extension, and the PNG is written beside OutPath with its extension changed.
		if (!FPaths::GetExtension(OutPath).Equals(TEXT("exr"), ESearchCase::IgnoreCase))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("out_path must end in .exr, got '%s'."), *OutPath));
			return false;
		}
		if (Size < 1 || Size > 4096)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("size must be in 1-4096, got %d."), Size));
			return false;
		}

		const UMaterial* BaseMaterial = Material->GetMaterial();
		const EMaterialDomain Domain = BaseMaterial->MaterialDomain;
		if (View == EMaterialEvaluationView::Thumbnail && Domain != MD_Surface)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Material '%s': domain %s can't be rendered in the Thumbnail view; only Surface can."), *Material->GetPathName(), *StaticEnum<EMaterialDomain>()->GetNameStringByValue((int64)Domain)));
			return false;
		}
		if (Domain != MD_Surface && Domain != MD_DeferredDecal && Domain != MD_LightFunction && Domain != MD_UI)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Material '%s': domain %s can't be evaluated; only Surface, DeferredDecal, LightFunction and UI can."),
				*Material->GetPathName(), *StaticEnum<EMaterialDomain>()->GetNameStringByValue((int64)Domain)));
			return false;
		}

		TSet<FName> StaticNames;
		{
			TArray<FMaterialParameterInfo> Infos;
			TArray<FGuid> Ids;
			for (const EMaterialParameterType Type : { EMaterialParameterType::StaticSwitch, EMaterialParameterType::StaticComponentMask })
			{
				Material->GetAllParameterInfoOfType(Type, Infos, Ids);
				for (const FMaterialParameterInfo& Info : Infos)
				{
					StaticNames.Add(Info.Name);
				}
			}
		}
		auto CheckNames = [Material, &StaticNames](EMaterialParameterType Type, const TArray<FName>& Names)
		{
			TArray<FMaterialParameterInfo> Infos;
			TArray<FGuid> Ids;
			Material->GetAllParameterInfoOfType(Type, Infos, Ids);
			for (const FName Name : Names)
			{
				// A static parameter may share its name with a parameter of the overridden type, which is the one overridden.
				if (Infos.ContainsByPredicate([Name](const FMaterialParameterInfo& Info) { return Info.Name == Name; }))
				{
					continue;
				}
				if (StaticNames.Contains(Name))
				{
					UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is a static parameter; set it on an instance and evaluate that."), *Name.ToString()));
					return false;
				}
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("no parameter named %s in '%s'."), *Name.ToString(), *Material->GetPathName()));
				return false;
			}
			return true;
		};
		TArray<FName> ScalarNames;
		TArray<FName> VectorNames;
		TArray<FName> TextureNames;
		Parameters.Scalars.GetKeys(ScalarNames);
		Parameters.Vectors.GetKeys(VectorNames);
		Parameters.Textures.GetKeys(TextureNames);
		return CheckNames(EMaterialParameterType::Scalar, ScalarNames) && CheckNames(EMaterialParameterType::Vector, VectorNames) && CheckNames(EMaterialParameterType::Texture, TextureNames);
	}

	// Draws an evaluation whose compile finished to ExrPath; returns the error, empty if it was written.
	FString RenderEvaluation(const UE::MaterialEditor::ShaderQuery::FCompileRecord& Record, UE::MaterialEditor::Evaluation::FMaterialEvaluationResource& Resource, int32 Size, float Time, const FString& ExrPath)
	{
		using namespace UE::MaterialEditor;

		const UMaterialInterface* Material = Record.Material.Get();
		if (Material == nullptr)
		{
			return ShaderQuery::MaterialChangedError;
		}
		const TArray<FString>& Errors = Resource.GetCompileErrors();
		if (!Errors.IsEmpty() && Record.bTranslationFailed)
		{
			return FString::Printf(TEXT("Material '%s' failed to translate for %s %s: %s"), *Material->GetPathName(),
				*ShaderQuery::GetPlatformName(Record.Platform).ToString(), *ShaderQuery::DescribeQualityLevel(Record.QualityLevel), *Errors[0]);
		}
		if (!Errors.IsEmpty())
		{
			return Errors[0];
		}

		FString Error;
		Resource.RenderToFiles(Size, Time, ExrPath, Error);
		return Error;
	}

	FString RenderThumbnailEvaluation(const UE::MaterialEditor::ShaderQuery::FCompileRecord& Record, UE::MaterialEditor::Evaluation::FMaterialThumbnailEvaluation& ThumbnailEvaluation, int32 Size, float Time, const FString& ExrPath)
	{
		using namespace UE::MaterialEditor;

		UMaterialInterface* Material = ThumbnailEvaluation.GetMaterial();
		UMaterialInstanceDynamic* RenderMaterial = ThumbnailEvaluation.GetRenderMaterial();
		if (Material == nullptr || RenderMaterial == nullptr || !Record.Material.IsValid() || Record.Resource == nullptr)
		{
			return ShaderQuery::MaterialChangedError;
		}
		const TArray<FString>& Errors = Record.Resource->GetCompileErrors();
		if (!Errors.IsEmpty() && Record.bTranslationFailed)
		{
			return FString::Printf(TEXT("Material '%s' failed to translate for %s %s: %s"), *Material->GetPathName(), *ShaderQuery::GetPlatformName(Record.Platform).ToString(), *ShaderQuery::DescribeQualityLevel(Record.QualityLevel), *Errors[0]);
		}
		if (!Errors.IsEmpty())
		{
			return Errors[0];
		}

		RenderMaterial->EnsureIsComplete();

		FString Error;
		ThumbnailEvaluation.RenderToFiles(Size, Time, ExrPath, Error);
		return Error;
	}

	// Resolves the arguments every shader query call takes; raises and returns false if one is unusable.
	bool ResolveArguments(UMaterialInterface* Material, FName Platform, EMaterialEditingQualityLevel QualityLevel, UMaterialInterface*& OutOwner, EShaderPlatform& OutPlatform, EMaterialQualityLevel::Type& OutQualityLevel)
	{
		using namespace UE::MaterialEditor::ShaderQuery;

		if (!RequireMaterialAndRenderer(Material) || !ResolvePlatform(Platform, OutPlatform))
		{
			return false;
		}
		OutOwner = GetShaderMapOwner(Material);
		return ResolveQualityLevel(OutOwner, OutPlatform, QualityLevel, OutQualityLevel);
	}
}

void UMaterialShaderMapSnapshot::BeginDestroy()
{
	CompiledShaderMap.SafeRelease();
	Super::BeginDestroy();
}

UAsyncFunctionResultString* UMaterialShaderMapSnapshot::GetShaderSourceAsync(const FMaterialShaderRecord& Record) const
{
	const bool bInThisMap = Shaders.ContainsByPredicate([&Record](const FMaterialShaderRecord& Shader)
	{
		return Shader.Platform == Record.Platform
			&& Shader.QualityLevel == Record.QualityLevel
			&& Shader.ShaderType == Record.ShaderType
			&& Shader.VertexFactory == Record.VertexFactory
			&& Shader.PermutationId == Record.PermutationId
			&& Shader.Pipeline == Record.Pipeline;
	});
	if (!bInThisMap)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s/%s permutation %d (pipeline %s, %s) is not in this shader map."),
			*Record.VertexFactory.ToString(), *Record.ShaderType.ToString(), Record.PermutationId, *Record.Pipeline.ToString(), *Record.Platform.ToString()));
		return nullptr;
	}

	UAsyncFunctionResultString* Result = NewObject<UAsyncFunctionResultString>();
	const FShaderType* ShaderType = FindShaderTypeByName(FHashedName(Record.ShaderType));
	const FVertexFactoryType* VertexFactoryType = Record.VertexFactory.IsNone() ? nullptr : FVertexFactoryType::GetVFByName(FHashedName(Record.VertexFactory));
	const FMemoryImageString* StoredSource = CompiledShaderMap && ShaderType ? CompiledShaderMap->GetShaderSource(VertexFactoryType, ShaderType, Record.PermutationId) : nullptr;
	if (StoredSource && !StoredSource->IsEmpty())
	{
		Result->SetValue(FString(**StoredSource));
	}
	else
	{
		Result->SetError(FString::Printf(TEXT("The shader map has no source for %s/%s permutation %d."), *Record.VertexFactory.ToString(), *Record.ShaderType.ToString(), Record.PermutationId));
	}
	return Result;
}

UMaterialEditorSubsystem::UMaterialEditorSubsystem() = default;

UMaterialEditorSubsystem::~UMaterialEditorSubsystem() = default;

void UMaterialEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Compiles = MakeUnique<UE::MaterialEditor::ShaderQuery::FCompiles>();
}

void UMaterialEditorSubsystem::Deinitialize()
{
	Compiles.Reset();
	Super::Deinitialize();
}

TArray<FName> UMaterialEditorSubsystem::GetShaderPlatforms() const
{
	return UE::MaterialEditor::ShaderQuery::GetShaderPlatformNames();
}

FName UMaterialEditorSubsystem::GetRunningShaderPlatform() const
{
	return UE::MaterialEditor::ShaderQuery::GetPlatformName(GMaxRHIShaderPlatform);
}

TArray<FMaterialShaderId> UMaterialEditorSubsystem::ListShaders(UMaterialInterface* Material, FName Platform, EMaterialEditingQualityLevel QualityLevel)
{
	using namespace UE::MaterialEditor;

	UMaterialInterface* Owner = nullptr;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	EMaterialQualityLevel::Type MaterialQualityLevel = EMaterialQualityLevel::Num;
	if (!SubsystemImpl::ResolveArguments(Material, Platform, QualityLevel, Owner, ShaderPlatform, MaterialQualityLevel))
	{
		return {};
	}

	TArray<FMaterialShaderId> Shaders;
	FString Error;
	if (!ShaderQuery::ListShaders(Owner, ShaderPlatform, MaterialQualityLevel, Shaders, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Material '%s' failed to translate for %s %s: %s"),
			*Material->GetPathName(), *ShaderQuery::GetPlatformName(ShaderPlatform).ToString(), *ShaderQuery::DescribeQualityLevel(MaterialQualityLevel), *Error));
		return {};
	}
	return Shaders;
}

FMaterialTranslation UMaterialEditorSubsystem::GetMaterialTranslation(UMaterialInterface* Material, FName Platform, EMaterialEditingQualityLevel QualityLevel)
{
	using namespace UE::MaterialEditor;

	UMaterialInterface* Owner = nullptr;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	EMaterialQualityLevel::Type MaterialQualityLevel = EMaterialQualityLevel::Num;
	if (!SubsystemImpl::ResolveArguments(Material, Platform, QualityLevel, Owner, ShaderPlatform, MaterialQualityLevel))
	{
		return {};
	}

	FMaterialTranslation Translation;
	FString Error;
	if (!ShaderQuery::TranslateMaterial(Owner, ShaderPlatform, MaterialQualityLevel, Translation, Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Material '%s' failed to translate for %s %s: %s"),
			*Material->GetPathName(), *ShaderQuery::GetPlatformName(ShaderPlatform).ToString(), *ShaderQuery::DescribeQualityLevel(MaterialQualityLevel), *Error));
		return {};
	}

	Translation.Material = Material;
	Translation.ShaderMapOwner = Owner;
	Translation.Platform = ShaderQuery::GetPlatformName(ShaderPlatform);
	Translation.QualityLevel = ShaderQuery::ToScriptQualityLevel(MaterialQualityLevel);
	return Translation;
}

UAsyncFunctionResultString* UMaterialEditorSubsystem::EvaluateExpressionAsync(UMaterialInterface* Material, UMaterialExpression* Expression, const FString& OutPath, int32 OutputIndex, int32 Size, float Time, const FMaterialParameterOverrides& Parameters, EMaterialEvaluationView View)
{
	using namespace UE::MaterialEditor;

	UMaterialInterface* Owner = nullptr;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
	if (!SubsystemImpl::ResolveArguments(Material, NAME_None, EMaterialEditingQualityLevel::Default, Owner, ShaderPlatform, QualityLevel))
	{
		return nullptr;
	}

	if (View == EMaterialEvaluationView::Thumbnail)
	{
		if (!SubsystemImpl::CheckEvaluationArguments(Material, OutPath, Size, Parameters, View))
		{
			return nullptr;
		}

		TSharedRef<Evaluation::FMaterialThumbnailEvaluation> Thumbnail = MakeShared<Evaluation::FMaterialThumbnailEvaluation>(Material, Parameters);
		UMaterialInterface* RenderMaterial = Thumbnail->GetRenderMaterial();
		UMaterialInterface* RenderOwner = ShaderQuery::GetShaderMapOwner(RenderMaterial);
		EMaterialQualityLevel::Type RenderQualityLevel = EMaterialQualityLevel::Num;
		if (!ShaderQuery::ResolveQualityLevel(RenderOwner, ShaderPlatform, EMaterialEditingQualityLevel::Default, RenderQualityLevel))
		{
			return nullptr;
		}

		const FString ThumbnailExrPath = FPaths::ConvertRelativePathToFull(OutPath);
		UAsyncFunctionResultString* ThumbnailResult = NewObject<UAsyncFunctionResultString>();
		FMaterialResource* ThumbnailResource = new FMaterialResource();
		ThumbnailResource->SetMaterial(RenderOwner->GetMaterial(), Cast<UMaterialInstance>(RenderOwner), ShaderPlatform, RenderQualityLevel);
		Compiles->CompileResource(ThumbnailResource, RenderMaterial, RenderOwner, ShaderPlatform, RenderQualityLevel, ThumbnailResult, [Thumbnail, ThumbnailExrPath, Size, Time](ShaderQuery::FCompileRecord& Record)
		{
			const FString Error = SubsystemImpl::RenderThumbnailEvaluation(Record, *Thumbnail, Size, Time, ThumbnailExrPath);
			if (Error.IsEmpty())
			{
				CastChecked<UAsyncFunctionResultString>(Record.Result)->SetValue(ThumbnailExrPath);
			}
			else
			{
				Record.Result->SetError(Error);
			}
		});
		return ThumbnailResult;
	}

	UMaterial* BaseMaterial = Material->GetMaterial();
	if (!Expression || !BaseMaterial->GetPartial<FMaterialBuildData>().GetExpressions().Contains(Expression))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("expression %s is not in the graph of '%s', the base material of '%s'. For a node inside a material function, pass the function call."),
			Expression ? *Expression->GetPathName() : TEXT("None"), *BaseMaterial->GetPathName(), *Material->GetPathName()));
		return nullptr;
	}
	if (!Expression->GetOutputs().IsValidIndex(OutputIndex))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("expression %s has no output %d (it has %d)."), *Expression->GetName(), OutputIndex, Expression->GetOutputs().Num()));
		return nullptr;
	}
	if (!SubsystemImpl::CheckEvaluationArguments(Material, OutPath, Size, Parameters, View))
	{
		return nullptr;
	}

	const FString ExrPath = FPaths::ConvertRelativePathToFull(OutPath);
	UAsyncFunctionResultString* Result = NewObject<UAsyncFunctionResultString>();
	Evaluation::FMaterialEvaluationResource* Resource = new Evaluation::FMaterialEvaluationResource(Material, Owner, QualityLevel, Expression, OutputIndex, Parameters);
	Compiles->CompileResource(Resource, Material, Owner, ShaderPlatform, QualityLevel, Result, [Resource, ExrPath, Size, Time](ShaderQuery::FCompileRecord& Record)
		{
			const FString Error = SubsystemImpl::RenderEvaluation(Record, *Resource, Size, Time, ExrPath);
			if (Error.IsEmpty())
			{
				CastChecked<UAsyncFunctionResultString>(Record.Result)->SetValue(ExrPath);
			}
			else
			{
				Record.Result->SetError(Error);
			}
		});
	return Result;
}

UMaterialShaderMapResult* UMaterialEditorSubsystem::CompileShaderMapAsync(UMaterialInterface* Material, FName Platform, EMaterialEditingQualityLevel QualityLevel)
{
	using namespace UE::MaterialEditor;

	UMaterialInterface* Owner = nullptr;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	EMaterialQualityLevel::Type MaterialQualityLevel = EMaterialQualityLevel::Num;
	if (!SubsystemImpl::ResolveArguments(Material, Platform, QualityLevel, Owner, ShaderPlatform, MaterialQualityLevel))
	{
		return nullptr;
	}

	UMaterialShaderMapResult* Result = NewObject<UMaterialShaderMapResult>();
	Compiles->CompileShaderMap(Material, Owner, ShaderPlatform, MaterialQualityLevel, Result);
	return Result;
}
