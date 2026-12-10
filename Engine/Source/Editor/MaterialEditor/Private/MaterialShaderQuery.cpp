// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialShaderQuery.h"

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MaterialEditorSubsystem.h"
#include "MaterialStatsCommon.h"
#include "Materials/Material.h"
#include "Materials/MaterialInsights.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialSharedBuild.h"
#include "Misc/Compression.h"
#include "Misc/StringBuilder.h"
#include "RHI.h"
#include "Shader.h"
#include "ShaderCompiler.h"
#include "ShaderCore.h"
#include "UnrealEngine.h"
#include "VertexFactory.h"

namespace UE::MaterialEditor::ShaderQuery
{
	const TCHAR* const MaterialChangedError = TEXT("material changed during compile");

	namespace Private
	{
		// Bound resource counts live in the optional data at the end of the shader's code, which may be compressed.
		const FShaderCodePackedResourceCounts* FindPackedResourceCounts(FMaterialShaderMap& ShaderMap, const FShader& Shader, TArray<uint8>& OutCodeStorage)
		{
			const FShaderMapResourceCode* Code = ShaderMap.GetResourceCode();
			if (Code == nullptr)
			{
				return nullptr;
			}

			const int32 Index = Code->ShaderHashes.IndexOfByKey(Shader.GetOutputHash());
			if (!Code->ShaderCodeResources.IsValidIndex(Index))
			{
				return nullptr;
			}

			const FShaderCodeResource& Resource = Code->ShaderCodeResources[Index];
			TConstArrayView<uint8> CodeView = Resource.GetCodeView();
			const int32 UncompressedSize = Resource.GetUncompressedSize();
			if (CodeView.Num() != UncompressedSize)
			{
				OutCodeStorage.SetNumUninitialized(UncompressedSize);
				if (!FCompression::UncompressMemory(GetShaderCompressionFormat(), OutCodeStorage.GetData(), UncompressedSize, CodeView.GetData(), CodeView.Num()))
				{
					return nullptr;
				}
				CodeView = OutCodeStorage;
			}

			if (CodeView.IsEmpty())
			{
				return nullptr;
			}
			return FShaderCodeReader(CodeView).FindOptionalData<FShaderCodePackedResourceCounts>();
		}

		// The Platform Stats panel compiles preview resources, which keep landscape layer blends that a cooked material
		// culls. A query reports the shaders the material ships with, and must match what ListShaders translates.
		class FShaderQueryMaterialResource : public FMaterialResourceStats
		{
		public:
			virtual bool IsPreview() const override { return false; }

			uint32 GetCompilingShaderMapId() const
			{
				return GetGameThreadCompilingShaderMapId();
			}
		};

		using FShaderLayoutKey = TTuple<const FVertexFactoryType*, const FShaderType*, const FShaderPipelineType*, int32>;

		void FillShaderId(FMaterialShaderId& OutId, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, const FShaderPipelineType* PipelineType, int32 PermutationId)
		{
			OutId.Platform = GetPlatformName(Platform);
			OutId.QualityLevel = ToScriptQualityLevel(QualityLevel);
			OutId.Frequency = FName(GetShaderFrequencyString(ShaderType->GetFrequency(), false));
			OutId.ShaderType = ShaderType->GetFName();
			OutId.VertexFactory = VertexFactoryType ? VertexFactoryType->GetFName() : NAME_None;
			OutId.bIsMeshMaterialShader = ShaderType->GetMeshMaterialShaderType() != nullptr;
			OutId.PermutationId = PermutationId;
			OutId.Pipeline = PipelineType ? PipelineType->GetFName() : NAME_None;
		}

		// Translates for any platform with insights, so the IR text is kept even for a platform the editor does not render.
		class FTranslationMaterialResource : public FMaterialResource
		{
		public:
			virtual bool IsPersistent() const override { return false; }
			virtual bool ShouldCaptureMaterialInsightsOnAnyPlatform() const override { return true; }
		};

		FMaterialShaderMapId BuildOwnerShaderMapId(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, const ITargetPlatform* TargetPlatform)
		{
			FTranslationMaterialResource Resource;
			Resource.SetMaterial(Owner->GetMaterial(), Cast<UMaterialInstance>(Owner), Platform, QualityLevel);
			FMaterialShaderMapId ShaderMapId;
			Resource.BuildShaderMapId(ShaderMapId, TargetPlatform);
			return ShaderMapId;
		}

		UMaterialShaderMapSnapshot* MakeShaderMapSnapshot(FCompileRecord& Record)
		{
			UMaterialShaderMapSnapshot* Snapshot = NewObject<UMaterialShaderMapSnapshot>();
			Snapshot->Material = Record.Material;
			Snapshot->ShaderMapOwner = Record.Owner;
			Snapshot->Platform = GetPlatformName(Record.Platform);
			Snapshot->QualityLevel = ToScriptQualityLevel(Record.QualityLevel);
			Snapshot->CompileErrors = Record.Resource->GetCompileErrors();
			Snapshot->CompileSeconds = (float)(FPlatformTime::Seconds() - Record.StartSeconds);
			Snapshot->TranslationSeconds = (float)Record.TranslationSeconds;

			FMaterialShaderMap* ShaderMap = Record.Resource->GetGameThreadShaderMap();
			if (ShaderMap == nullptr || !Snapshot->CompileErrors.IsEmpty())
			{
				return Snapshot;
			}

			// The editor also compiles the shaders it otherwise compiles on demand (debug view modes), when they happen to
			// finish with the rest. They are not in the shader map of a cook, so a cook map's records are the cook layout's.
			TSet<FShaderLayoutKey> CookLayout;
			const bool bFilterToCookLayout = Record.TargetPlatform != nullptr;
			if (bFilterToCookLayout)
			{
				TArray<FString> LayoutErrors;
				ForEachMaterialShaderInLayout_GameThread(Record.Owner.Get(), Record.Platform, Record.QualityLevel, Record.TargetPlatform, ShaderMap, LayoutErrors,
					[&CookLayout](const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, const FShaderPipelineType* PipelineType, int32 PermutationId)
					{
						CookLayout.Add(FShaderLayoutKey(VertexFactoryType, ShaderType, PipelineType, PermutationId));
					});
			}

			TMap<FShaderLayoutKey, const FMaterialShaderCompileTime*> CompileTimes;
			CompileTimes.Reserve(Record.CompileTimes.Num());
			for (const FMaterialShaderCompileTime& Time : Record.CompileTimes)
			{
				CompileTimes.Add(FShaderLayoutKey(Time.VertexFactoryType, Time.ShaderType, Time.PipelineType, Time.PermutationId), &Time);
			}

			TMap<FShaderId, TShaderRef<FShader>> Shaders;
			ShaderMap->GetShaderList(Shaders);
			Snapshot->Shaders.Reserve(Shaders.Num());
			TArray<uint8> CodeStorage;
			for (const TPair<FShaderId, TShaderRef<FShader>>& Pair : Shaders)
			{
				const FShaderId& Id = Pair.Key;
				const FShaderPipelineType* PipelineType = Id.ShaderPipelineName.IsNone() ? nullptr : FShaderPipelineType::GetShaderPipelineTypeByName(Id.ShaderPipelineName);
				if (bFilterToCookLayout && !CookLayout.Contains(FShaderLayoutKey(Id.VFType, Id.Type, PipelineType, Id.PermutationId)))
				{
					continue;
				}
				FShader& Shader = *Pair.Value.GetShader();

				FMaterialShaderRecord& ShaderRecord = Snapshot->Shaders.AddDefaulted_GetRef();
				FillShaderId(ShaderRecord, Record.Platform, Record.QualityLevel, Id.VFType, Id.Type, PipelineType, Id.PermutationId);
				ShaderRecord.Instructions = (int32)Shader.GetNumInstructions();
				ShaderRecord.TextureSamplers = (int32)Shader.GetNumTextureSamplers();
				ShaderRecord.CodeBytes = (int32)Shader.GetCodeSize();
				if (const FMaterialShaderCompileTime* const* Time = CompileTimes.Find(FShaderLayoutKey(Id.VFType, Id.Type, PipelineType, Id.PermutationId)))
				{
					ShaderRecord.CompileSeconds = (float)(*Time)->CompileSeconds;
					ShaderRecord.PreprocessSeconds = (float)(*Time)->PreprocessSeconds;
				}

				if (const FShaderCodePackedResourceCounts* Counts = FindPackedResourceCounts(*ShaderMap, Shader, CodeStorage))
				{
					ShaderRecord.Samplers = Counts->NumSamplers;
					ShaderRecord.SRVs = Counts->NumSRVs;
					ShaderRecord.UniformBuffers = Counts->NumCBs;
					ShaderRecord.UAVs = Counts->NumUAVs;
				}

				for (const FGenericShaderStat& Stat : ShaderMap->GetShaderStatistics(Shader))
				{
					if (((uint8)Stat.Flags & (uint8)FGenericShaderStat::EFlags::Hidden) == 0)
					{
						TStringBuilder<64> Value;
						Visit([&Value](const auto& StoredValue) { Value << StoredValue; }, Stat.Value);
						ShaderRecord.PlatformStats.Add(Stat.StatName, FString(Value));
					}
				}
			}

			Snapshot->CompiledShaderMap = ShaderMap;
			return Snapshot;
		}

		/**
		 * The running platform compiles even when the project does not target the editor's host platform. A preview
		 * platform is left out: it stands in for a device in the editor, and its shader layout is not the one the cook
		 * builds for that device.
		 */
		bool IsQueryablePlatform(EShaderPlatform Platform)
		{
			return Platform == GMaxRHIShaderPlatform
				|| (FMaterialStatsUtils::CanCompileMaterialsForPlatform(Platform) && !FDataDrivenShaderPlatformInfo::GetIsPreviewPlatform(Platform));
		}
	}

	TArray<FName> GetShaderPlatformNames()
	{
		TArray<FName> Names;
		for (int32 PlatformIndex = 0; PlatformIndex < SP_NumPlatforms; ++PlatformIndex)
		{
			const EShaderPlatform Platform = (EShaderPlatform)PlatformIndex;
			if (Private::IsQueryablePlatform(Platform))
			{
				Names.Add(GetPlatformName(Platform));
			}
		}
		return Names;
	}

	FName GetPlatformName(EShaderPlatform Platform)
	{
		return FDataDrivenShaderPlatformInfo::GetName(Platform);
	}

	EMaterialQualityLevel::Type GetActiveQualityLevel()
	{
		return GetCachedScalabilityCVars().MaterialQualityLevel;
	}

	EMaterialEditingQualityLevel ToScriptQualityLevel(EMaterialQualityLevel::Type QualityLevel)
	{
		switch (QualityLevel)
		{
		case EMaterialQualityLevel::Low:
			return EMaterialEditingQualityLevel::Low;
		case EMaterialQualityLevel::Medium:
			return EMaterialEditingQualityLevel::Medium;
		case EMaterialQualityLevel::High:
			return EMaterialEditingQualityLevel::High;
		case EMaterialQualityLevel::Epic:
			return EMaterialEditingQualityLevel::Epic;
		default:
			return EMaterialEditingQualityLevel::Default;
		}
	}

	bool ResolvePlatform(FName Name, EShaderPlatform& OutPlatform)
	{
		if (Name.IsNone())
		{
			OutPlatform = GMaxRHIShaderPlatform;
			return true;
		}

		const EShaderPlatform Platform = FDataDrivenShaderPlatformInfo::GetShaderPlatformFromName(Name);
		if (Platform == SP_NumPlatforms || !Private::IsQueryablePlatform(Platform))
		{
			TArray<FString> Known;
			for (const FName KnownName : GetShaderPlatformNames())
			{
				Known.Add(KnownName.ToString());
			}
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Unknown shader platform '%s'. This editor can compile for: %s."), *Name.ToString(), *FString::Join(Known, TEXT(", "))));
			return false;
		}

		OutPlatform = Platform;
		return true;
	}

	bool ResolveQualityLevel(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialEditingQualityLevel QualityLevel, EMaterialQualityLevel::Type& OutQualityLevel)
	{
		switch (QualityLevel)
		{
		case EMaterialEditingQualityLevel::Default:
			OutQualityLevel = GetMaterialQualityLevelForCooking(Owner, Platform, GetActiveQualityLevel());
			return true;
		case EMaterialEditingQualityLevel::Low:
			OutQualityLevel = EMaterialQualityLevel::Low;
			return true;
		case EMaterialEditingQualityLevel::Medium:
			OutQualityLevel = EMaterialQualityLevel::Medium;
			return true;
		case EMaterialEditingQualityLevel::High:
			OutQualityLevel = EMaterialQualityLevel::High;
			return true;
		case EMaterialEditingQualityLevel::Epic:
			OutQualityLevel = EMaterialQualityLevel::Epic;
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Unknown quality level %d."), (int32)QualityLevel));
		return false;
	}

	FString DescribeQualityLevel(EMaterialQualityLevel::Type QualityLevel)
	{
		return QualityLevel < EMaterialQualityLevel::Num ? LexToString(QualityLevel) : FString(TEXT("Default"));
	}

	UMaterialInterface* GetShaderMapOwner(UMaterialInterface* Material)
	{
		UMaterialInterface* Current = Material;
		while (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Current))
		{
			if (Instance->bHasStaticPermutationResource || Instance->Parent == nullptr)
			{
				break;
			}
			Current = Instance->Parent;
		}
		return Current;
	}

	const ITargetPlatform* GetTargetPlatform(EShaderPlatform Platform)
	{
		const FName ShaderFormat = LegacyShaderPlatformToShaderFormat(Platform);
		const ITargetPlatform* Fallback = nullptr;
		for (const ITargetPlatform* TargetPlatform : GetTargetPlatformManagerRef().GetTargetPlatforms())
		{
			TArray<FName> Formats;
			TargetPlatform->GetAllPossibleShaderFormats(Formats);
			if (!Formats.Contains(ShaderFormat))
			{
				continue;
			}

			// The game target is what the cook builds a client's shaders for; editor targets keep editor-only shaders.
			if (!TargetPlatform->HasEditorOnlyData() && !TargetPlatform->IsServerOnly())
			{
				if (!TargetPlatform->IsClientOnly())
				{
					return TargetPlatform;
				}
				Fallback = Fallback ? Fallback : TargetPlatform;
			}
		}
		return Fallback;
	}

	bool ListShaders(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, TArray<FMaterialShaderId>& OutShaders, FString& OutError)
	{
		TArray<FString> Errors;
		const bool bTranslated = ForEachMaterialShaderInLayout_GameThread(Owner, Platform, QualityLevel, GetTargetPlatform(Platform), nullptr, Errors,
			[&OutShaders, Platform, QualityLevel](const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, const FShaderPipelineType* PipelineType, int32 PermutationId)
			{
				Private::FillShaderId(OutShaders.AddDefaulted_GetRef(), Platform, QualityLevel, VertexFactoryType, ShaderType, PipelineType, PermutationId);
			});

		if (!bTranslated)
		{
			OutError = Errors[0];
		}
		return bTranslated;
	}

	bool TranslateMaterial(UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, FMaterialTranslation& OutTranslation, FString& OutError)
	{
		Private::FTranslationMaterialResource Resource;
		Resource.SetMaterial(Owner->GetMaterial(), Cast<UMaterialInstance>(Owner), Platform, QualityLevel);

		FMaterialShaderMapId ShaderMapId;
		Resource.BuildShaderMapId(ShaderMapId, nullptr);
		OutTranslation.bUsesNewTranslator = ShaderMapId.bUsingNewHLSLGenerator;

		FString Source;
		const bool bTranslated = Resource.GetMaterialExpressionSource(Source);
		if (!bTranslated)
		{
			const TArray<FString>& Errors = Resource.GetCompileErrors();
			OutError = Errors.IsEmpty() ? FString(TEXT("translation failed")) : Errors[0];
			return false;
		}

		// The new translator's pass captured the insights; the legacy comparison pass that follows it adds no IR of its own.
		const FMaterialInsights* Insights = Resource.GetMaterialInsights();
		OutTranslation.Mir = OutTranslation.bUsesNewTranslator && Insights ? Insights->IRString : FString();
		OutTranslation.MaterialSource = MoveTemp(Source);
		return true;
	}

	FCompiles::~FCompiles()
	{
		FTSTicker::RemoveTicker(TickerHandle);

		// Failing a result runs script code, which must not find a record half destroyed.
		Completing = MoveTemp(Records);
		for (TUniquePtr<FCompileRecord>& Record : Completing)
		{
			DestroyResource(*Record);
		}
		for (TUniquePtr<FCompileRecord>& Record : Completing)
		{
			Record->Result->SetError(TEXT("the editor is shutting down"));
		}
		Completing.Reset();
	}

	void FCompiles::CompileShaderMap(UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, UMaterialShaderMapResult* Result)
	{
		Private::FShaderQueryMaterialResource* Resource = new Private::FShaderQueryMaterialResource();
		Resource->SetMaterial(Owner->GetMaterial(), Cast<UMaterialInstance>(Owner), Platform, QualityLevel);
		StartRecord(Resource, Resource, Material, Owner, Platform, QualityLevel, GetTargetPlatform(Platform), Result, [](FCompileRecord& Record)
		{
			CastChecked<UMaterialShaderMapResult>(Record.Result)->SetValue(Private::MakeShaderMapSnapshot(Record));
		});
	}

	void FCompiles::CompileResource(FMaterial* Resource, UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, UAsyncFunctionResult* Result, TFunction<void(FCompileRecord& Record)>&& OnCompiled)
	{
		StartRecord(Resource, nullptr, Material, Owner, Platform, QualityLevel, nullptr, Result, MoveTemp(OnCompiled));
	}

	void FCompiles::StartRecord(FMaterial* Resource, Private::FShaderQueryMaterialResource* ShaderQueryResource, UMaterialInterface* Material, UMaterialInterface* Owner, EShaderPlatform Platform, EMaterialQualityLevel::Type QualityLevel, const ITargetPlatform* TargetPlatform, UAsyncFunctionResult* Result, TFunction<void(FCompileRecord& Record)>&& OnCompiled)
	{
		FCompileRecord& Record = *Records.Add_GetRef(MakeUnique<FCompileRecord>());
		Record.Result = Result;
		Record.Material = Material;
		Record.OnCompiled = MoveTemp(OnCompiled);
		Record.Owner = Owner;
		Record.BaseMaterial = Owner->GetMaterial();
		Record.Platform = Platform;
		Record.QualityLevel = QualityLevel;
		Record.TargetPlatform = TargetPlatform;
		Record.Resource = Resource;
		Record.ShaderQueryResource = ShaderQueryResource;
		Record.StartSeconds = FPlatformTime::Seconds();
		Resource->BuildShaderMapId(Record.ShaderMapId, TargetPlatform);
		Record.OwnerShaderMapId = Private::BuildOwnerShaderMapId(Owner, Platform, QualityLevel, TargetPlatform);

		Resource->BeginCacheShaders(Record.ShaderMapId, EMaterialShaderPrecompileMode::Default, TargetPlatform);
		const bool bFoundInMemory = Resource->GetGameThreadShaderMap() != nullptr;
		Record.TranslationSeconds = bFoundInMemory ? 0.0 : FPlatformTime::Seconds() - Record.StartSeconds;
		Record.bCachingShaders = !bFoundInMemory;
		FinishCachingShaders(Record);

		if (!TickerHandle.IsValid())
		{
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("MaterialEditorSubsystemShaderQuery"), 0.0f, [this](float DeltaTime)
			{
				return Tick(DeltaTime);
			});
		}
	}

	void FCompiles::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (TArray<TUniquePtr<FCompileRecord>>* List : { &Records, &Completing })
		{
			for (TUniquePtr<FCompileRecord>& Record : *List)
			{
				Collector.AddReferencedObject(Record->Result);
				// The compiling resource points at the material and instance it compiles, which may be referenced by nothing else.
				if (Record->Resource)
				{
					Record->Resource->AddReferencedObjects(Collector);
				}
			}
		}
	}

	FString FCompiles::GetReferencerName() const
	{
		return TEXT("UE::MaterialEditor::ShaderQuery::FCompiles");
	}

	void FCompiles::FinishCachingShaders(FCompileRecord& Record)
	{
		if (!Record.bCachingShaders)
		{
			return;
		}

		// IsCompilationFinished finishes caching once the derived data cache lookup is done: on a miss it translates the
		// material and submits the compile jobs, whose results are processed on a later tick, so no job is missed.
		const double StartSeconds = FPlatformTime::Seconds();
		Record.Resource->IsCompilationFinished();
		if (Record.Resource->IsCachingShaders())
		{
			return;
		}
		Record.TranslationSeconds += FPlatformTime::Seconds() - StartSeconds;
		Record.bCachingShaders = false;
		// Submitted jobs finish on a later tick, so errors already here are the translation's.
		Record.bTranslationFailed = !Record.Resource->GetCompileErrors().IsEmpty();
		if (Record.ShaderQueryResource)
		{
			Record.RecordingCompilingId = Record.ShaderQueryResource->GetCompilingShaderMapId();
			UE::MaterialShaderCompileTimes::StartRecording(Record.RecordingCompilingId);
		}
	}

	void FCompiles::StopRecordingCompileTimes(FCompileRecord& Record)
	{
		if (Record.RecordingCompilingId != 0u)
		{
			Record.CompileTimes = UE::MaterialShaderCompileTimes::StopRecording(Record.RecordingCompilingId);
			Record.RecordingCompilingId = 0u;
		}
	}

	void FCompiles::DestroyResource(FCompileRecord& Record)
	{
		StopRecordingCompileTimes(Record);
		if (Record.Resource)
		{
			// Another material may have joined the shader map compiling for Resource, or Resource joined one already
			// compiling, so the jobs are not Resource's to cancel. Leaving the compiling shader map cancels them once no
			// other material waits for them; only then is the pending cache lookup cancelled, which is Resource's alone.
			Record.Resource->PrepareDestroy_GameThread();
			Record.Resource->CancelCompilation();

			// FMaterial::DeferredDelete deletes at once when no game thread compile is pending, but the render thread may
			// not have seen the end of the compile yet, so always delete on the render thread.
			ENQUEUE_RENDER_COMMAND(DeleteShaderQueryMaterialResource)([Resource = TRefCountPtr<FMaterial>(Record.Resource)](FRHICommandListImmediate& RHICmdList) mutable
			{
				FMaterial* ResourceToDelete = Resource.GetReference();
				ResourceToDelete->PrepareDestroy_RenderThread();
				Resource.SafeRelease();
				delete ResourceToDelete;
			});
			Record.Resource = nullptr;
		}
	}

	bool FCompiles::Tick(float DeltaTime)
	{
		check(Completing.IsEmpty());

		for (int32 Index = 0; Index < Records.Num(); )
		{
			FCompileRecord& Record = *Records[Index];
			if (!Record.Result->IsCanceled())
			{
				// A deleted or reparented material fails at once: the resource must not outlive what it compiles. A
				// reparented request may still share the base material while it renders with another shader map owner.
				UMaterialInterface* Owner = Record.Owner.Get();
				const UMaterial* BaseMaterial = Record.BaseMaterial.Get();
				UMaterialInterface* Material = Record.Material.Get();
				if (Owner == nullptr || BaseMaterial == nullptr || Owner->GetMaterial() != BaseMaterial || (Material && GetShaderMapOwner(Material) != Owner))
				{
					Record.Error = MaterialChangedError;
				}
				else
				{
					FinishCachingShaders(Record);
					if (!Record.Resource->IsCompilationFinished())
					{
						++Index;
						continue;
					}

					// An edit gives the material a new shader map id. The shader compiler drops a shader map compiled for a
					// material that changed since, leaving no map and no error.
					FMaterialShaderMapId CurrentId;
					Record.Resource->BuildShaderMapId(CurrentId, Record.TargetPlatform);
					if (!(CurrentId == Record.ShaderMapId) || !(Private::BuildOwnerShaderMapId(Owner, Record.Platform, Record.QualityLevel, Record.TargetPlatform) == Record.OwnerShaderMapId))
					{
						Record.Error = MaterialChangedError;
					}
					else if (Record.Resource->GetGameThreadShaderMap() == nullptr && Record.Resource->GetCompileErrors().IsEmpty())
					{
						Record.Error = TEXT("the compile produced no shader map");
					}
					else
					{
						Completing.Add(MoveTemp(Records[Index]));
						Records.RemoveAt(Index);
						continue;
					}
				}
			}

			DestroyResource(Record);
			if (!Record.Error.IsEmpty())
			{
				Completing.Add(MoveTemp(Records[Index]));
			}
			Records.RemoveAt(Index);
		}

		for (TUniquePtr<FCompileRecord>& Record : Completing)
		{
			StopRecordingCompileTimes(*Record);
			if (!Record->Error.IsEmpty())
			{
				Record->Result->SetError(Record->Error);
			}
			else if (!Record->Result->IsCanceled())
			{
				Record->OnCompiled(*Record);
			}
		}
		for (TUniquePtr<FCompileRecord>& Record : Completing)
		{
			DestroyResource(*Record);
		}
		Completing.Reset();

		if (Records.IsEmpty())
		{
			TickerHandle.Reset();
			return false;
		}
		return true;
	}
}
