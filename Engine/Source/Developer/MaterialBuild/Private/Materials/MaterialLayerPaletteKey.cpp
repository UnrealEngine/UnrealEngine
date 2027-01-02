// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialLayerPaletteKey.h"

#if WITH_EDITOR

#include "Containers/UnrealString.h"
#include "Engine/ITextureBuildHost.h"
#include "Engine/Texture.h"
#include "Engine/TextureCollection.h"
#include "Hash/xxhash.h"
#include "MaterialCachedData.h"
#include "MaterialShared.h"
#include "Materials/IMaterialCompileHost.h"
#include "Materials/MaterialCachedDataAnalysis.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialFunctionInterfaceEditorFunctions.h"
#include "Materials/MaterialLayerPalette.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameters.h"
#include "Materials/MaterialShaderMapBuildPrivate.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticParameterSet.h"
#include "Textures/TextureSamplerType.h"
#include "VT/RuntimeVirtualTexture.h"

FGuid FMaterialLayerPaletteKey::MakeHashGuid(uint64 Hash, EIdTag Tag)
{
	return FGuid(static_cast<uint32>(Hash >> 32), static_cast<uint32>(Hash), 0x444C4B30u /* DLK0 */, static_cast<uint32>(Tag));
}

void FMaterialLayerPaletteKey::HashParameterInfo(FXxHash64Builder& Hasher, const FMaterialParameterInfo& Info)
{
	// Names compare without case, and the casing of a name depends on what the process registered first.
	const FString Name = Info.Name.ToString().ToLower();
	const int32 NameLength = Name.Len();
	const int32 Association = static_cast<int32>(Info.Association);
	const int32 Index = Info.Index;
	Hasher.Update(&NameLength, sizeof(NameLength));
	Hasher.Update(*Name, NameLength * sizeof(TCHAR));
	Hasher.Update(&Association, sizeof(Association));
	Hasher.Update(&Index, sizeof(Index));
}

void FMaterialLayerPaletteKey::HashObjectPath(FXxHash64Builder& Hasher, const UObject* Object)
{
	const FString Path = GetPathNameSafe(Object);
	const int32 PathLength = Path.Len();
	Hasher.Update(&PathLength, sizeof(PathLength));
	Hasher.Update(*Path, PathLength * sizeof(TCHAR));
}

void FMaterialLayerPaletteKey::HashTextureCodeProperties(FXxHash64Builder& Hasher, const UTexture* Texture)
{
	uint8 Properties[5] = {};
	uint64 CompileState = 0;
	float AspectRatio = 1.0f;
	if (Texture)
	{
		CompileState = UE::Textures::GetTextureCompileRelevantStateHash(Texture);
		Properties[0] = 1;
		Properties[1] = static_cast<uint8>(Texture->GetTextureAddressX());
		Properties[2] = static_cast<uint8>(Texture->GetTextureAddressY());
		Properties[3] = static_cast<uint8>(Texture->GetTextureAddressZ());
		Properties[4] = (Texture->IsUDIM() ? 1 : 0) | (Texture->VirtualTextureStreaming ? 2 : 0) | (Texture->IsHDRFormat() ? 4 : 0);
		const FIntPoint SourceSize = UTexture::GetBuildHost()->GetSourceSize(*Texture);
		if (SourceSize.X > 0 && SourceSize.Y > 0)
		{
			AspectRatio = static_cast<float>(SourceSize.X) / static_cast<float>(SourceSize.Y);
		}
	}
	Hasher.Update(Properties, sizeof(Properties));
	Hasher.Update(&CompileState, sizeof(CompileState));
	Hasher.Update(&AspectRatio, sizeof(AspectRatio));
}

void FMaterialLayerPaletteKey::HashSparseVolumeTextureCodeProperties(FXxHash64Builder& Hasher, const USparseVolumeTexture* Texture)
{
	uint8 Properties[4] = {};
	if (Texture)
	{
		Properties[0] = 1;
		Properties[1] = static_cast<uint8>(Texture->GetTextureAddressX());
		Properties[2] = static_cast<uint8>(Texture->GetTextureAddressY());
		Properties[3] = static_cast<uint8>(Texture->GetTextureAddressZ());
	}
	Hasher.Update(Properties, sizeof(Properties));
}

void FMaterialLayerPaletteKey::HashRuntimeVirtualTextureCodeProperties(FXxHash64Builder& Hasher, const URuntimeVirtualTexture* Texture)
{
	const uint8 Properties[2] = { static_cast<uint8>(Texture ? 1 : 0), static_cast<uint8>(Texture && Texture->GetAdaptivePageTable() ? 1 : 0) };
	Hasher.Update(Properties, sizeof(Properties));
}

void FMaterialLayerPaletteKey::HashTextureCodeOverrides(FXxHash64Builder& Hasher, const UMaterialFunctionInstance& Instance)
{
	const uint8 TextureCollectionSeparator = 0xFD;
	Hasher.Update(&TextureCollectionSeparator, sizeof(TextureCollectionSeparator));
	for (const FTextureCollectionParameterValue& Value : Instance.TextureCollectionParameterValues)
	{
		HashParameterInfo(Hasher, Value.ParameterInfo);
		HashObjectPath(Hasher, Value.ParameterValue);
		const uint8 bIsVirtual = Value.ParameterValue && Value.ParameterValue->IsVirtualCollection() ? 1 : 0;
		Hasher.Update(&bIsVirtual, sizeof(bIsVirtual));
	}
	const uint8 TextureSeparator = 0xFC;
	Hasher.Update(&TextureSeparator, sizeof(TextureSeparator));
	for (const FTextureParameterValue& Value : Instance.TextureParameterValues)
	{
		HashParameterInfo(Hasher, Value.ParameterInfo);
		HashTextureCodeProperties(Hasher, Value.ParameterValue);
	}
	const uint8 SparseVolumeTextureSeparator = 0xFB;
	Hasher.Update(&SparseVolumeTextureSeparator, sizeof(SparseVolumeTextureSeparator));
	for (const FSparseVolumeTextureParameterValue& Value : Instance.SparseVolumeTextureParameterValues)
	{
		HashParameterInfo(Hasher, Value.ParameterInfo);
		HashSparseVolumeTextureCodeProperties(Hasher, Value.ParameterValue);
	}
	const uint8 RuntimeVirtualTextureSeparator = 0xFA;
	Hasher.Update(&RuntimeVirtualTextureSeparator, sizeof(RuntimeVirtualTextureSeparator));
	for (const FRuntimeVirtualTextureParameterValue& Value : Instance.RuntimeVirtualTextureParameterValues)
	{
		HashParameterInfo(Hasher, Value.ParameterInfo);
		HashRuntimeVirtualTextureCodeProperties(Hasher, Value.ParameterValue);
	}
}

uint64 FMaterialLayerPaletteKey::HashInstanceChainCodeOverrides(const UMaterialFunctionInterface* Entry)
{
	FXxHash64Builder Hasher;
	// The walk is bounded, a corrupt parent chain can loop.
	TArray<const UMaterialFunctionInstance*, TInlineAllocator<8>> Visited;
	for (const UMaterialFunctionInstance* Instance = Cast<UMaterialFunctionInstance>(Entry); Instance && !Visited.Contains(Instance); Instance = Cast<UMaterialFunctionInstance>(Instance->Parent))
	{
		Visited.Add(Instance);
		const int32 Level = Visited.Num();
		Hasher.Update(&Level, sizeof(Level));
		for (const FStaticSwitchParameter& Switch : Instance->StaticSwitchParameterValues)
		{
			if (!Switch.bOverride)
			{
				continue;
			}
			HashParameterInfo(Hasher, Switch.ParameterInfo);
			const uint8 Value = Switch.Value ? 1 : 0;
			Hasher.Update(&Value, sizeof(Value));
		}
		const uint8 MaskSeparator = 0xFF;
		Hasher.Update(&MaskSeparator, sizeof(MaskSeparator));
		for (const FStaticComponentMaskParameter& Mask : Instance->StaticComponentMaskParameterValues)
		{
			if (!Mask.bOverride)
			{
				continue;
			}
			HashParameterInfo(Hasher, Mask.ParameterInfo);
			const uint8 Value = (Mask.R ? 1 : 0) | (Mask.G ? 2 : 0) | (Mask.B ? 4 : 0) | (Mask.A ? 8 : 0);
			Hasher.Update(&Value, sizeof(Value));
		}
		const uint8 CollectionSeparator = 0xFE;
		Hasher.Update(&CollectionSeparator, sizeof(CollectionSeparator));
		for (const FParameterCollectionParameterValue& Value : Instance->ParameterCollectionParameterValues)
		{
			HashParameterInfo(Hasher, Value.ParameterInfo);
			HashObjectPath(Hasher, Value.ParameterValue);
		}
		HashTextureCodeOverrides(Hasher, *Instance);
	}
	return Hasher.Finalize().Hash;
}

void FMaterialLayerPaletteKey::AppendEntryIds(const UMaterialFunctionInterface* Entry, TArray<FGuid>& InOutIds)
{
	const UMaterialFunction* BaseFunction = Entry ? Entry->GetBaseFunction() : nullptr;
	if (!BaseFunction)
	{
		InOutIds.Add(FGuid());
		return;
	}

	// The code of a case is its base function, the functions that one calls and the overrides along the instance chain
	// that change it. The state ids of the entry and of its parent instances change on value edits, which do not change the code.
	InOutIds.Add(BaseFunction->StateId);

	// Sorted, the order functions are visited in says nothing about the code.
	TArray<FGuid, TInlineAllocator<16>> DependencyIds;
	TArray<uint64, TInlineAllocator<16>> DependencyTextureHashes;
	BaseFunction->GetPartial<FMaterialFunctionInterfaceEditorFunctions>().IterateDependentFunctions([&DependencyIds, &DependencyTextureHashes](UMaterialFunctionInterface* Dependency)
	{
		if (Dependency)
		{
			DependencyIds.AddUnique(Dependency->StateId);
		}
		// The state id of an instance changes when its overrides do, not when a texture they bind does.
		const UMaterialFunctionInstance* Instance = Cast<UMaterialFunctionInstance>(Dependency);
		if (Instance && (!Instance->TextureParameterValues.IsEmpty() || !Instance->TextureCollectionParameterValues.IsEmpty()
			|| !Instance->SparseVolumeTextureParameterValues.IsEmpty() || !Instance->RuntimeVirtualTextureParameterValues.IsEmpty()))
		{
			FXxHash64Builder Hasher;
			Hasher.Update(&Instance->StateId, sizeof(Instance->StateId));
			HashTextureCodeOverrides(Hasher, *Instance);
			DependencyTextureHashes.AddUnique(Hasher.Finalize().Hash);
		}
		return true;
	});
	DependencyIds.Sort();
	InOutIds.Append(DependencyIds);
	if (!DependencyTextureHashes.IsEmpty())
	{
		DependencyTextureHashes.Sort();
		const uint64 TexturesHash = FXxHash64::HashBuffer(DependencyTextureHashes.GetData(), DependencyTextureHashes.Num() * sizeof(uint64)).Hash;
		InOutIds.Add(MakeHashGuid(TexturesHash, EIdTag::DependencyTextureOverrides));
	}

	InOutIds.Add(MakeHashGuid(HashInstanceChainCodeOverrides(Entry), EIdTag::EntryStaticOverrides));
}

void FMaterialLayerPaletteKey::AppendIds(const FMaterialLayerPalette& Palette, TArray<FGuid>& InOutIds)
{
	// The counts tell where the layers end and the blends start.
	const uint64 EntryCounts = (static_cast<uint64>(Palette.Layers.Num()) << 32) | static_cast<uint64>(static_cast<uint32>(Palette.Blends.Num()));
	InOutIds.Add(MakeHashGuid(EntryCounts, EIdTag::EntryCounts));

	// Ids are appended in palette order and never deduplicated, the index of an entry is the index of its case.
	for (const TObjectPtr<UMaterialFunctionInterface>& Layer : Palette.Layers)
	{
		AppendEntryIds(Layer, InOutIds);
	}
	for (const TObjectPtr<UMaterialFunctionInterface>& Blend : Palette.Blends)
	{
		AppendEntryIds(Blend, InOutIds);
	}
}

void FMaterialLayerPaletteKey::AddFunctionInstanceCollectionOverrides(FMaterialCachedExpressionData& CachedData, UMaterialFunctionInterface* Function)
{
	if (!Function)
	{
		return;
	}

	auto AddOverrides = [&CachedData](UMaterialFunctionInterface* TreeFunction) -> bool
	{
		const UMaterialFunctionInstance* Instance = Cast<UMaterialFunctionInstance>(TreeFunction);
		if (!Instance)
		{
			return true;
		}
		for (const FParameterCollectionParameterValue& Value : Instance->ParameterCollectionParameterValues)
		{
			if (UMaterialParameterCollection* Collection = Value.ParameterValue)
			{
				FMaterialParameterCollectionInfo NewInfo;
				NewInfo.ParameterCollection = Collection;
				NewInfo.StateId = Collection->StateId;
				CachedData.ParameterCollectionInfos.AddUnique(NewInfo);
			}
		}
		return true;
	};
	Function->GetPartial<FMaterialFunctionInterfaceEditorFunctions>().IterateDependentFunctions(AddOverrides);
	AddOverrides(Function);
}

TArray<FString> FMaterialLayerPaletteKey::GetExistingIncludeFilePaths(const FMaterialCachedExpressionData& PaletteData, EShaderPlatform ShaderPlatform)
{
	TArray<FString> Paths;
	if (PaletteData.EditorOnlyData)
	{
		TArray<FShaderCompilerError> Errors;
		for (const FString& Path : PaletteData.EditorOnlyData->ExpressionIncludeFilePaths)
		{
			// As in ValidateMaterialCachedExpressionData, a path that names no file is left out. Passing Errors keeps it from being logged as an error.
			const FString SourcePath = Path.IsEmpty() ? FString() : GetShaderSourceFilePath(Path, &Errors);
			if (!SourcePath.IsEmpty() && FPaths::FileExists(SourcePath) && TryGetShaderFileHash(*Path, ShaderPlatform))
			{
				Paths.Add(Path);
			}
		}
		Paths.Sort();
	}
	return Paths;
}

TArray<FString> FMaterialLayerPaletteKey::GatherIncludeFilePaths(const FMaterialLayerPalette& Palette, EShaderPlatform ShaderPlatform)
{
	FMaterialCachedExpressionData PaletteData;
	UE::MaterialBuild::AnalyzeFunctionReferences(PaletteData, Palette.Layers);
	UE::MaterialBuild::AnalyzeFunctionReferences(PaletteData, Palette.Blends);
	return GetExistingIncludeFilePaths(PaletteData, ShaderPlatform);
}

void FMaterialLayerPaletteKey::AppendToShaderMapId(const FMaterialLayerPalette& Palette, EShaderPlatform ShaderPlatform, FMaterialShaderMapId& ShaderMapId)
{
	AppendIds(Palette, ShaderMapId.ReferencedFunctions);

	// The entries are not part of the cached expression data of the material, so what they reference is gathered here.
	FMaterialCachedExpressionData PaletteData;
	UE::MaterialBuild::AnalyzeFunctionReferences(PaletteData, Palette.Layers);
	UE::MaterialBuild::AnalyzeFunctionReferences(PaletteData, Palette.Blends);
	for (const TObjectPtr<UMaterialFunctionInterface>& Entry : Palette.Layers)
	{
		AddFunctionInstanceCollectionOverrides(PaletteData, Entry.Get());
	}
	for (const TObjectPtr<UMaterialFunctionInterface>& Entry : Palette.Blends)
	{
		AddFunctionInstanceCollectionOverrides(PaletteData, Entry.Get());
	}

	for (const FMaterialParameterCollectionInfo& CollectionInfo : PaletteData.ParameterCollectionInfos)
	{
		// PostLoad can give a collection a new id, and nothing else loads the collection an override of a function instance binds.
		if (UMaterialParameterCollection* Collection = CollectionInfo.ParameterCollection)
		{
			Collection->ConditionalPostLoad();
			ShaderMapId.ReferencedParameterCollections.AddUnique(Collection->StateId);
		}
	}
	if (const TArray<FString> IncludeFilePaths = GetExistingIncludeFilePaths(PaletteData, ShaderPlatform); !IncludeFilePaths.IsEmpty())
	{
		FXxHash64Builder Hasher;
		Hasher.Update(&ShaderMapId.ExpressionIncludesHash, sizeof(ShaderMapId.ExpressionIncludesHash));
		for (const FString& Path : IncludeFilePaths)
		{
			const FShaderHash& FileHash = GetShaderFileHash(*Path, ShaderPlatform);
			Hasher.Update(&FileHash.Hash, sizeof(FileHash.Hash));
		}
		ShaderMapId.ExpressionIncludesHash = Hasher.Finalize().Hash;
	}
	if (PaletteData.EditorOnlyData && !PaletteData.EditorOnlyData->ReferencedExternalCodeExpressionClasses.IsEmpty())
	{
		const uint64 PaletteHash = UE::Materials::GetMaterialCompileHost().GetExternalCodeReferencesHash(PaletteData);
		FXxHash64Builder Hasher;
		Hasher.Update(&ShaderMapId.ExternalCodeReferencesHash, sizeof(ShaderMapId.ExternalCodeReferencesHash));
		Hasher.Update(&PaletteHash, sizeof(PaletteHash));
		ShaderMapId.ExternalCodeReferencesHash = Hasher.Finalize().Hash;
	}

	// As for the functions a material calls, see FMaterialBuildData::GetForceRecompileTextureIdsHash: the compile relevant
	// state of the textures the expressions of the entries and of the functions they call reference.
	if (UE::MaterialBuild::GTextureStateInShaderMapHash)
	{
		uint64 TexturesHash = 0;
		for (const FMaterialFunctionInfo& FunctionInfo : PaletteData.FunctionInfos)
		{
			if (!FunctionInfo.Function)
			{
				continue;
			}
			for (const TObjectPtr<UMaterialExpression>& Expression : FunctionInfo.Function->GetExpressions())
			{
				if (Expression)
				{
					TexturesHash += Expression->GetTexturesForceMaterialRecompileHash();
				}
			}
		}
		ShaderMapId.TextureReferencesHash += TexturesHash;
	}
}

#endif // WITH_EDITOR
