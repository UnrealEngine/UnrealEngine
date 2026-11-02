// Copyright Epic Games, Inc. All Rights Reserved.

#include "MLDeformerScriptingSubsystem.h"

#include "Algo/Sort.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Animation/MeshDeformer.h"
#include "AssetToolsModule.h"
#include "Components/ExternalMorphSet.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/EditorPerformanceSettings.h"
#include "Engine/SkeletalMesh.h"
#include "GeometryCache.h"
#include "GeometryCacheMeshData.h"
#include "GeometryCacheTrack.h"
#include "Containers/BitArray.h"
#include "FileHelpers.h"
#include "HAL/PlatformTime.h"
#include "IAssetTools.h"
#include "JsonObjectConverter.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MLDeformerAsset.h"
#include "MLDeformerAssetFactory.h"
#include "MLDeformerComponent.h"
#include "MLDeformerEditorActor.h"
#include "MLDeformerEditorModel.h"
#include "MLDeformerEditorModule.h"
#include "MLDeformerEditorToolkit.h"
#include "MLDeformerGeomCacheHelpers.h"
#include "MLDeformerGeomCacheModel.h"
#include "MLDeformerGeomCacheTrainingInputAnim.h"
#include "MLDeformerInputInfo.h"
#include "MLDeformerModel.h"
#include "MLDeformerModelRegistry.h"
#include "MLDeformerMorphModel.h"
#include "MLDeformerMorphModelEditorModel.h"
#include "MLDeformerMorphModelInstance.h"
#include "MLDeformerPerfCounter.h"
#include "MLDeformerSampler.h"
#include "MLDeformerTestHelpers.h"
#include "MLDeformerVizSettings.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedSlowTask.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Modules/ModuleManager.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RHIGPUReadback.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SkeletalMeshDeformerHelpers.h"
#include "SkeletalRenderPublic.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Stack.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MLDeformerScriptingSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogMLDeformerScripting, Log, All);

namespace UE::MLDeformer::Scripting
{
	namespace ErrorCode
	{
		static const TCHAR* const InvalidArgument = TEXT("InvalidArgument");
		static const TCHAR* const NotFound = TEXT("NotFound");
		static const TCHAR* const NotSupported = TEXT("NotSupported");
		static const TCHAR* const Failed = TEXT("Failed");
	}

	/** Raises a script error prefixed with "[Code:Argument]", which Python gets as an exception and AI tools as an error result. */
	static void RaiseError(const TCHAR* Code, const TCHAR* Argument, const FString& Message)
	{
		const FString FullMessage = FString::Printf(TEXT("[%s:%s] %s"), Code, Argument, *Message);
		if (FFrame::GetThreadLocalTopStackFrame())
		{
			UKismetSystemLibrary::RaiseScriptError(FullMessage);
		}
		else
		{
			UE_LOGF(LogMLDeformerScripting, Error, "%ls", *FullMessage);
		}
	}

	static FString ToJsonString(const TSharedRef<FJsonObject>& Object)
	{
		FString Output;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Output);
		FJsonSerializer::Serialize(Object, Writer);
		return Output;
	}

	static TSharedRef<FJsonObject> MakeErrorObject(const FString& Code, const FString& Message)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("code"), Code);
		Object->SetStringField(TEXT("message"), Message);
		return Object;
	}

	static bool ValidateAsset(UMLDeformerAsset* Asset, const TCHAR* Argument)
	{
		if (!Asset)
		{
			RaiseError(ErrorCode::InvalidArgument, Argument, TEXT("Asset is null."));
			return false;
		}
		if (!Asset->GetModel())
		{
			RaiseError(ErrorCode::InvalidArgument, Argument, FString::Printf(TEXT("Asset '%s' has no model."), *Asset->GetPathName()));
			return false;
		}
		return true;
	}

	static UClass* FindModelClass(const FString& ModelTypeName)
	{
		FMLDeformerEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FMLDeformerEditorModule>("MLDeformerFrameworkEditor");
		for (const TPair<UClass*, FOnGetEditorModelInstance>& Pair : EditorModule.GetModelRegistry().GetRegisteredModels())
		{
			UClass* ModelClass = Pair.Key;
			if (ModelClass && (ModelClass->GetName() == ModelTypeName || ModelClass->GetPathName() == ModelTypeName))
			{
				return ModelClass;
			}
		}
		return nullptr;
	}

	static bool IsGeneratedDataProperty(const FProperty* Property)
	{
		static const TSet<FName> SettingsContainers =
		{
			FName("BoneIncludeList"), FName("CurveIncludeList"), FName("BoneGroups"), FName("CurveGroups"),
			FName("BoneMaskInfoMap"), FName("BoneGroupMaskInfoMap")
		};
		static const TSet<FName> GeneratedNames =
		{
			FName("MorphTargetDeltas"), FName("MorphTargetErrors"), FName("MorphTargetErrorOrder"), FName("MorphTargetsMinMaxWeights"),
			FName("CompressedMorphDataSizeInBytes"), FName("UncompressedMorphDataSizeInBytes"), FName("InputInfo"), FName("VertexMap"),
			FName("NumBaseMeshVerts"), FName("NumTargetMeshVerts"), FName("TrainingDataProcessorSettings"), FName("VizSettings")
		};
		if (Property->HasAnyPropertyFlags(CPF_Deprecated | CPF_Transient | CPF_EditConst))
		{
			return true;
		}
		const bool bContainer = Property->IsA<FArrayProperty>() || Property->IsA<FMapProperty>() || Property->IsA<FSetProperty>();
		if (!Property->HasAnyPropertyFlags(CPF_Edit) &&
			(Property->IsA<FObjectPropertyBase>() || (bContainer && !SettingsContainers.Contains(Property->GetFName()))))
		{
			return true;
		}
		return GeneratedNames.Contains(Property->GetFName());
	}

	static TSharedRef<FJsonObject> ExportObjectSettings(UObject* Object)
	{
		TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		if (!Object)
		{
			return Result;
		}
		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			FProperty* Property = *It;
			if (IsGeneratedDataProperty(Property))
			{
				continue;
			}
			const void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Object);
			TSharedPtr<FJsonValue> Value = FJsonObjectConverter::UPropertyToJsonValue(Property, ValuePtr, 0, 0);
			if (Value.IsValid())
			{
				Result->SetField(Property->GetName(), Value);
			}
		}
		return Result;
	}

	static FProperty* FindPropertyCaseInsensitive(UClass* Class, const FString& Name)
	{
		for (TFieldIterator<FProperty> It(Class); It; ++It)
		{
			if (It->GetName().Equals(Name, ESearchCase::IgnoreCase))
			{
				return *It;
			}
		}
		return nullptr;
	}

	static void NotifyPropertyChanged(UMLDeformerModel* Model, FProperty* Property)
	{
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Model->PostEditChangeProperty(Event);
	}

	/** Turns a package path such as /Game/Foo/Bar into the object path /Game/Foo/Bar.Bar that object and soft object properties import. */
	static TSharedPtr<FJsonValue> NormalizeObjectPaths(const FProperty* Property, const TSharedPtr<FJsonValue>& Value)
	{
		if (!Value.IsValid() || !Property)
		{
			return Value;
		}
		if (Property->IsA<FObjectPropertyBase>() || Property->IsA<FSoftObjectProperty>())
		{
			FString Path;
			if (Value->TryGetString(Path) && !Path.IsEmpty() && !Path.Contains(TEXT(".")) && !Path.Equals(TEXT("None"), ESearchCase::IgnoreCase))
			{
				const UObject* Object = LoadObject<UObject>(nullptr, *Path);
				if (Object)
				{
					return MakeShared<FJsonValueString>(Object->GetPathName());
				}
				FString ObjectName = FPackageName::GetShortName(Path);
				return MakeShared<FJsonValueString>(Path + TEXT(".") + ObjectName);
			}
			return Value;
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			const TArray<TSharedPtr<FJsonValue>>* Elements = nullptr;
			if (Value->TryGetArray(Elements))
			{
				TArray<TSharedPtr<FJsonValue>> Normalized;
				Normalized.Reserve(Elements->Num());
				for (const TSharedPtr<FJsonValue>& Element : *Elements)
				{
					Normalized.Add(NormalizeObjectPaths(ArrayProperty->Inner, Element));
				}
				return MakeShared<FJsonValueArray>(Normalized);
			}
			return Value;
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (Value->TryGetObject(Object) && Object->IsValid())
			{
				TSharedRef<FJsonObject> Normalized = MakeShared<FJsonObject>();
				for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : (*Object)->Values)
				{
					const FString Key(Pair.Key);
					FProperty* Field = nullptr;
					for (TFieldIterator<FProperty> It(StructProperty->Struct); It; ++It)
					{
						if (It->GetName().Equals(Key, ESearchCase::IgnoreCase))
						{
							Field = *It;
							break;
						}
					}
					Normalized->SetField(Field ? Field->GetName() : Key, Field ? NormalizeObjectPaths(Field, Pair.Value) : Pair.Value);
				}
				return MakeShared<FJsonValueObject>(Normalized);
			}
			return Value;
		}
		return Value;
	}

	static bool ImportProperty(UObject* Target, UMLDeformerModel* NotifyModel, FProperty* Property, const TSharedPtr<FJsonValue>& InValue, FString& OutError)
	{
		const TSharedPtr<FJsonValue> Value = NormalizeObjectPaths(Property, InValue);
		void* ValuePtr = Property->ContainerPtrToValuePtr<void>(Target);
		Target->PreEditChange(Property);
		FText FailReason;
		if (!FJsonObjectConverter::JsonValueToUProperty(Value, Property, ValuePtr, 0, 0, false, &FailReason))
		{
			OutError = FailReason.ToString();
			return false;
		}
		NotifyPropertyChanged(NotifyModel, Property);
		return true;
	}

	static TArray<FBoneReference> MakeBoneReferences(const TArray<TSharedPtr<FJsonValue>>& Names)
	{
		TArray<FBoneReference> Result;
		Result.Reserve(Names.Num());
		for (const TSharedPtr<FJsonValue>& Name : Names)
		{
			FString BoneName;
			if (Name.IsValid() && Name->TryGetString(BoneName))
			{
				FBoneReference& Reference = Result.AddDefaulted_GetRef();
				Reference.BoneName = FName(*BoneName);
			}
		}
		return Result;
	}

	static double CyclesToMicroseconds(int32 Cycles)
	{
		return static_cast<double>(Cycles) * FPlatformTime::GetSecondsPerCycle() * 1000000.0;
	}

	static void AddErrorIfAny(TArray<TSharedPtr<FJsonValue>>& Errors, const TCHAR* Code, const FText& Text)
	{
		if (!Text.IsEmpty())
		{
			Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(Code, Text.ToString())));
		}
	}

	static TSharedRef<FJsonObject> MakeDistributionObject(TArray<float>& Values, double Sum, double SumSquares, double MaxValue)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		const int32 Count = Values.Num();
		Object->SetNumberField(TEXT("count"), Count);
		if (Count == 0)
		{
			return Object;
		}
		Algo::Sort(Values);
		const auto Percentile = [&Values, Count](double Fraction)
		{
			const int32 Index = FMath::Clamp(static_cast<int32>(Fraction * (Count - 1)), 0, Count - 1);
			return static_cast<double>(Values[Index]);
		};
		Object->SetNumberField(TEXT("mean"), Sum / Count);
		Object->SetNumberField(TEXT("rms"), FMath::Sqrt(SumSquares / Count));
		Object->SetNumberField(TEXT("max"), MaxValue);
		Object->SetNumberField(TEXT("p50"), Percentile(0.5));
		Object->SetNumberField(TEXT("p90"), Percentile(0.9));
		Object->SetNumberField(TEXT("p99"), Percentile(0.99));
		return Object;
	}

	struct FOutlierRecord
	{
		int32 Frame = 0;
		int32 Vertex = 0;
		float Error = 0.0f;
		float GroundTruthLength = 0.0f;
		float PredictedLength = 0.0f;
	};

	/** Reads the deformer graph output buffers of a skeletal mesh component back from the GPU. Returns false when no deformer wrote them. */
	static bool ReadbackDeformerOutput(USkeletalMeshComponent* Component, int32 LODIndex, TArray<FVector3f>& OutPositions, TArray<FVector3f>& OutNormals, TArray<FVector3f>& OutTangents, FString& OutError)
	{
		FSkeletalMeshObject* MeshObject = Component->MeshObject;
		if (!MeshObject)
		{
			OutError = TEXT("The component has no render mesh object; it has not been registered or rendered yet.");
			return false;
		}
		if (MeshObject->IsNaniteMesh())
		{
			OutError = TEXT("Deformer output readback is not supported for Nanite skeletal meshes.");
			return false;
		}
		const FSkeletalMeshRenderData& RenderData = MeshObject->GetSkeletalMeshRenderData();
		if (!RenderData.LODRenderData.IsValidIndex(LODIndex))
		{
			OutError = FString::Printf(TEXT("LOD %d does not exist."), LODIndex);
			return false;
		}
		const uint32 NumVertices = RenderData.LODRenderData[LODIndex].GetNumVertices();
		TArray<uint8> PositionBytes;
		TArray<uint8> TangentBytes;
		bool bHasPositions = false;
		bool bHasTangents = false;
		ENQUEUE_RENDER_COMMAND(MLDeformerScriptingReadback)(
			[MeshObject, LODIndex, &PositionBytes, &TangentBytes, &bHasPositions, &bHasTangents](FRHICommandListImmediate& RHICmdList)
			{
				FRDGBuilder GraphBuilder(RHICmdList);
				FRDGBuffer* PositionBuffer = FSkeletalMeshDeformerHelpers::GetAllocatedPositionBuffer(GraphBuilder, MeshObject, LODIndex);
				FRDGBuffer* TangentBuffer = FSkeletalMeshDeformerHelpers::GetAllocatedTangentBuffer(GraphBuilder, MeshObject, LODIndex);
				FRHIGPUBufferReadback PositionReadback(TEXT("MLDeformerScriptingPositionReadback"));
				FRHIGPUBufferReadback TangentReadback(TEXT("MLDeformerScriptingTangentReadback"));
				uint32 PositionSize = 0;
				uint32 TangentSize = 0;
				if (PositionBuffer)
				{
					PositionSize = PositionBuffer->Desc.GetSize();
					AddEnqueueCopyPass(GraphBuilder, &PositionReadback, PositionBuffer, PositionSize);
				}
				if (TangentBuffer)
				{
					TangentSize = TangentBuffer->Desc.GetSize();
					AddEnqueueCopyPass(GraphBuilder, &TangentReadback, TangentBuffer, TangentSize);
				}
				GraphBuilder.Execute();
				RHICmdList.SubmitAndBlockUntilGPUIdle();
				if (PositionBuffer && PositionReadback.IsReady())
				{
					const void* Data = PositionReadback.Lock(PositionSize);
					if (Data)
					{
						PositionBytes.SetNumUninitialized(PositionSize);
						FMemory::Memcpy(PositionBytes.GetData(), Data, PositionSize);
						bHasPositions = true;
					}
					PositionReadback.Unlock();
				}
				if (TangentBuffer && TangentReadback.IsReady())
				{
					const void* Data = TangentReadback.Lock(TangentSize);
					if (Data)
					{
						TangentBytes.SetNumUninitialized(TangentSize);
						FMemory::Memcpy(TangentBytes.GetData(), Data, TangentSize);
						bHasTangents = true;
					}
					TangentReadback.Unlock();
				}
			});
		FlushRenderingCommands();

		if (!bHasPositions && !bHasTangents)
		{
			OutError = TEXT("No deformer output buffers are allocated for this component; it has not been rendered with a deformer graph.");
			return false;
		}
		if (bHasPositions)
		{
			const uint32 Count = FMath::Min<uint32>(NumVertices, PositionBytes.Num() / sizeof(FVector3f));
			OutPositions.SetNumUninitialized(Count);
			FMemory::Memcpy(OutPositions.GetData(), PositionBytes.GetData(), Count * sizeof(FVector3f));
		}
		if (bHasTangents)
		{
			// Two packed 16 bit signed normalized vectors per vertex: TangentX followed by TangentZ.
			const uint32 BytesPerVertex = 16;
			const uint32 Count = FMath::Min<uint32>(NumVertices, TangentBytes.Num() / BytesPerVertex);
			OutNormals.SetNumUninitialized(Count);
			OutTangents.SetNumUninitialized(Count);
			const int16* Packed = reinterpret_cast<const int16*>(TangentBytes.GetData());
			const float Scale = 1.0f / 32767.0f;
			for (uint32 VertexIndex = 0; VertexIndex < Count; ++VertexIndex)
			{
				const int16* VertexData = Packed + VertexIndex * 8;
				OutTangents[VertexIndex] = FVector3f(VertexData[0] * Scale, VertexData[1] * Scale, VertexData[2] * Scale);
				OutNormals[VertexIndex] = FVector3f(VertexData[4] * Scale, VertexData[5] * Scale, VertexData[6] * Scale);
			}
		}
		return true;
	}

	static TSharedRef<FJsonObject> SummarizeVectors(const TArray<FVector3f>& Vectors, bool bReportLength)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		int32 NumFinite = 0;
		double MinLength = TNumericLimits<double>::Max();
		double MaxLength = 0.0;
		FVector3f Mean = FVector3f::ZeroVector;
		for (const FVector3f& Vector : Vectors)
		{
			if (!Vector.ContainsNaN())
			{
				++NumFinite;
				Mean += Vector;
				if (bReportLength)
				{
					const double Length = Vector.Length();
					MinLength = FMath::Min(MinLength, Length);
					MaxLength = FMath::Max(MaxLength, Length);
				}
			}
		}
		Object->SetNumberField(TEXT("count"), Vectors.Num());
		Object->SetNumberField(TEXT("finite_count"), NumFinite);
		if (NumFinite > 0)
		{
			Mean /= static_cast<float>(NumFinite);
			TArray<TSharedPtr<FJsonValue>> MeanArray = { MakeShared<FJsonValueNumber>(Mean.X), MakeShared<FJsonValueNumber>(Mean.Y), MakeShared<FJsonValueNumber>(Mean.Z) };
			Object->SetArrayField(TEXT("mean"), MeanArray);
			if (bReportLength)
			{
				Object->SetNumberField(TEXT("min_length"), MinLength);
				Object->SetNumberField(TEXT("max_length"), MaxLength);
			}
		}
		return Object;
	}

	static bool WriteVectorsToFile(const FString& FilePath, const TArray<FVector3f>& Positions, const TArray<FVector3f>& Normals, const TArray<FVector3f>& Tangents)
	{
		TArray<uint8> Bytes;
		const int32 Header[4] = { 0x4D4C4431, Positions.Num(), Normals.Num(), Tangents.Num() };
		Bytes.Append(reinterpret_cast<const uint8*>(Header), sizeof(Header));
		Bytes.Append(reinterpret_cast<const uint8*>(Positions.GetData()), Positions.Num() * sizeof(FVector3f));
		Bytes.Append(reinterpret_cast<const uint8*>(Normals.GetData()), Normals.Num() * sizeof(FVector3f));
		Bytes.Append(reinterpret_cast<const uint8*>(Tangents.GetData()), Tangents.Num() * sizeof(FVector3f));
		return FFileHelper::SaveArrayToFile(Bytes, *FilePath);
	}

	static void PoseTestActor(FMLDeformerEditorModel* EditorModel, int32 Frame)
	{
		FMLDeformerEditorActor* TestActor = EditorModel->FindEditorActor(ActorID_Test_MLDeformed);
		if (!TestActor)
		{
			return;
		}
		const double Time = EditorModel->GetTestTimeAtFrame(Frame);
		TestActor->SetPlayPosition(static_cast<float>(Time), true);
		USkeletalMeshComponent* SkelMeshComponent = TestActor->GetSkeletalMeshComponent();
		if (SkelMeshComponent)
		{
			SkelMeshComponent->TickAnimation(0.0f, false);
			SkelMeshComponent->RefreshBoneTransforms(nullptr);
			SkelMeshComponent->MarkRenderDynamicDataDirty();
		}
		UActorComponent* MLComponent = TestActor->GetMLDeformerComponent();
		if (MLComponent)
		{
			MLComponent->TickComponent(0.0f, LEVELTICK_All, nullptr);
		}
	}

	static UAnimSequence* SetTestAnimation(FMLDeformerEditorToolkit* Toolkit, FMLDeformerEditorModel* EditorModel, const FString& AnimSequencePath)
	{
		UMLDeformerModel* Model = EditorModel->GetModel();
		if (!Model)
		{
			return nullptr;
		}
		UMLDeformerVizSettings* VizSettings = Model->GetVizSettings();
		if (!VizSettings)
		{
			return nullptr;
		}
		UAnimSequence* PreviousAnim = VizSettings->GetTestAnimSequence();
		if (!AnimSequencePath.IsEmpty())
		{
			UAnimSequence* Anim = LoadObject<UAnimSequence>(nullptr, *AnimSequencePath);
			if (Anim)
			{
				VizSettings->SetTestAnimSequence(Anim);
				FProperty* Property = FindPropertyCaseInsensitive(VizSettings->GetClass(), TEXT("TestAnimSequence"));
				if (Property)
				{
					NotifyPropertyChanged(Model, Property);
				}
			}
		}
		Toolkit->SwitchVizMode(EMLDeformerVizMode::TestData);
		return PreviousAnim;
	}
}

using namespace UE::MLDeformer;
using namespace UE::MLDeformer::Scripting;

void UMLDeformerScriptingSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(StaticClass());
}

void UMLDeformerScriptingSubsystem::Deinitialize()
{
	for (TPair<FString, FJob>& Pair : Jobs)
	{
		if (Pair.Value.TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Pair.Value.TickerHandle);
		}
	}
	Jobs.Empty();
	if (UnthrottledEditorRequests > 0)
	{
		UnthrottledEditorRequests = 1;
		PopUnthrottledEditor();
	}
	ToolsetRegistration.Reset();
	Super::Deinitialize();
}

void UMLDeformerScriptingSubsystem::PushUnthrottledEditor()
{
	// Background CPU throttling stops the asset editor viewport from ticking and rendering, which stalls profile and readback jobs.
	if (UnthrottledEditorRequests++ == 0)
	{
		UEditorPerformanceSettings* Settings = GetMutableDefault<UEditorPerformanceSettings>();
		if (Settings)
		{
			bSavedThrottleCPUWhenNotForeground = Settings->bThrottleCPUWhenNotForeground;
			Settings->bThrottleCPUWhenNotForeground = false;
		}
	}
}

void UMLDeformerScriptingSubsystem::PopUnthrottledEditor()
{
	if (UnthrottledEditorRequests <= 0)
	{
		return;
	}
	if (--UnthrottledEditorRequests == 0)
	{
		UEditorPerformanceSettings* Settings = GetMutableDefault<UEditorPerformanceSettings>();
		if (Settings)
		{
			Settings->bThrottleCPUWhenNotForeground = bSavedThrottleCPUWhenNotForeground;
		}
	}
}

UObject* UMLDeformerScriptingSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UMLDeformerScriptingSubsystem>() : nullptr;
}

FString UMLDeformerScriptingSubsystem::ListModelTypes()
{
	FMLDeformerEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FMLDeformerEditorModule>("MLDeformerFrameworkEditor");
	const FMLDeformerEditorModelRegistry& Registry = EditorModule.GetModelRegistry();
	TArray<TSharedPtr<FJsonValue>> Types;
	for (const TPair<UClass*, FOnGetEditorModelInstance>& Pair : Registry.GetRegisteredModels())
	{
		UClass* ModelClass = Pair.Key;
		if (!ModelClass)
		{
			continue;
		}
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("name"), ModelClass->GetName());
		Entry->SetStringField(TEXT("class_path"), ModelClass->GetPathName());
		Entry->SetBoolField(TEXT("is_morph_model"), ModelClass->IsChildOf(UMLDeformerMorphModel::StaticClass()));
		Entry->SetBoolField(TEXT("is_geometry_cache_model"), ModelClass->IsChildOf(UMLDeformerGeomCacheModel::StaticClass()));
		Entry->SetBoolField(TEXT("is_default"), ModelClass == Registry.GetHighestPriorityModel());
		Types.Add(MakeShared<FJsonValueObject>(Entry));
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("model_types"), Types);
	return ToJsonString(Result);
}

UMLDeformerAsset* UMLDeformerScriptingSubsystem::CreateAsset(const FString& PackagePath, const FString& AssetName, const FString& ModelTypeName)
{
	if (PackagePath.IsEmpty() || AssetName.IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("PackagePath"), TEXT("PackagePath and AssetName must not be empty."));
		return nullptr;
	}
	UClass* ModelClass = ModelTypeName.IsEmpty() ? nullptr : FindModelClass(ModelTypeName);
	if (!ModelTypeName.IsEmpty() && !ModelClass)
	{
		RaiseError(ErrorCode::NotFound, TEXT("ModelTypeName"), FString::Printf(TEXT("No ML Deformer model type named '%s' is registered. See ListModelTypes."), *ModelTypeName));
		return nullptr;
	}
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	UMLDeformerFactory* Factory = NewObject<UMLDeformerFactory>();
	UMLDeformerAsset* Asset = Cast<UMLDeformerAsset>(AssetTools.CreateAsset(AssetName, PackagePath, UMLDeformerAsset::StaticClass(), Factory));
	if (!Asset)
	{
		RaiseError(ErrorCode::Failed, TEXT("AssetName"), FString::Printf(TEXT("Failed to create the asset %s/%s."), *PackagePath, *AssetName));
		return nullptr;
	}
	if (ModelClass && (!Asset->GetModel() || Asset->GetModel()->GetClass() != ModelClass))
	{
		SetModelType(Asset, ModelTypeName);
	}
	UMLDeformerModel* Model = Asset->GetModel();
	if (Model && Model->GetVizSettings() && !Model->GetVizSettings()->GetDeformerGraph())
	{
		FString GraphPath = Model->GetDefaultDeformerGraphAssetPath();
		if (GraphPath.IsEmpty() && Model->IsA<UMLDeformerMorphModel>())
		{
			GraphPath = TEXT("/DeformerGraph/Deformers/DG_LinearBlendSkin_Morph_Cloth");
		}
		if (!GraphPath.IsEmpty() && LoadObject<UMeshDeformer>(nullptr, *GraphPath))
		{
			SetDeformerGraph(Asset, GraphPath);
		}
	}
	return Asset;
}

bool UMLDeformerScriptingSubsystem::SetModelType(UMLDeformerAsset* Asset, const FString& ModelTypeName)
{
	if (!Asset)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Asset"), TEXT("Asset is null."));
		return false;
	}
	UClass* ModelClass = FindModelClass(ModelTypeName);
	if (!ModelClass)
	{
		RaiseError(ErrorCode::NotFound, TEXT("ModelTypeName"), FString::Printf(TEXT("No ML Deformer model type named '%s' is registered. See ListModelTypes."), *ModelTypeName));
		return false;
	}
	const UMLDeformerModel* OldModel = Asset->GetModel();
	if (OldModel && OldModel->GetClass() == ModelClass)
	{
		return true;
	}
	// The toolkit's own switch keeps the editor model, copied base settings and preview scene consistent, with its confirmation suppressed.
	FMLDeformerEditorToolkit* Toolkit = nullptr;
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, &Toolkit);
	if (!EditorModel || !Toolkit)
	{
		return false;
	}
	const bool bSwitched = Toolkit->SwitchModelType(ModelClass, true);
	if (bSwitched)
	{
		UMLDeformerModel* Model = Asset->GetModel();
		if (Model && Model->GetVizSettings() && !Model->GetVizSettings()->GetDeformerGraph())
		{
			FString GraphPath = Model->GetDefaultDeformerGraphAssetPath();
			if (GraphPath.IsEmpty() && Model->IsA<UMLDeformerMorphModel>())
			{
				GraphPath = TEXT("/DeformerGraph/Deformers/DG_LinearBlendSkin_Morph_Cloth");
			}
			if (!GraphPath.IsEmpty() && LoadObject<UMeshDeformer>(nullptr, *GraphPath))
			{
				SetDeformerGraph(Asset, GraphPath);
			}
		}
		Asset->MarkPackageDirty();
	}
	return bSwitched;
}

UMLDeformerModel* UMLDeformerScriptingSubsystem::GetModel(UMLDeformerAsset* Asset)
{
	if (!Asset)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Asset"), TEXT("Asset is null."));
		return nullptr;
	}
	return Asset->GetModel();
}

FString UMLDeformerScriptingSubsystem::GetConfiguration(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	UMLDeformerModel* Model = Asset->GetModel();
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	Result->SetStringField(TEXT("model_class"), Model->GetClass()->GetName());
	Result->SetStringField(TEXT("model_object"), Model->GetPathName());
	Result->SetBoolField(TEXT("is_trained"), Model->IsTrained());
	Result->SetObjectField(TEXT("model"), ExportObjectSettings(Model));
	Result->SetObjectField(TEXT("viz_settings"), ExportObjectSettings(Model->GetVizSettings()));
	if (Model->GetVizSettings())
	{
		Result->SetStringField(TEXT("viz_settings_class"), Model->GetVizSettings()->GetClass()->GetName());
	}
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::ApplyConfiguration(UMLDeformerAsset* Asset, const FString& JsonConfig)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	TSharedPtr<FJsonObject> Config;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonConfig);
	if (!FJsonSerializer::Deserialize(Reader, Config) || !Config.IsValid())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("JsonConfig"), TEXT("JsonConfig is not a JSON object."));
		return FString();
	}
	UMLDeformerModel* Model = Asset->GetModel();
	UMLDeformerVizSettings* VizSettings = Model->GetVizSettings();
	TArray<TSharedPtr<FJsonValue>> Applied;
	TArray<TSharedPtr<FJsonValue>> Errors;
	Asset->Modify();
	Model->Modify();

	for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : Config->Values)
	{
		const FString Key(Pair.Key);
		if (Key.Equals(TEXT("viz_settings"), ESearchCase::IgnoreCase))
		{
			const TSharedPtr<FJsonObject>* VizObject = nullptr;
			if (!Pair.Value->TryGetObject(VizObject) || !VizSettings)
			{
				Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("InvalidValue"), TEXT("viz_settings must be an object and the model must have visualization settings."))));
				continue;
			}
			VizSettings->Modify();
			for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& VizPair : (*VizObject)->Values)
			{
				const FString VizKey(VizPair.Key);
				FProperty* Property = FindPropertyCaseInsensitive(VizSettings->GetClass(), VizKey);
				if (!Property)
				{
					Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("UnknownProperty"), FString::Printf(TEXT("viz_settings.%s is not a property of %s."), *VizKey, *VizSettings->GetClass()->GetName()))));
					continue;
				}
				FString Error;
				if (ImportProperty(VizSettings, Model, Property, VizPair.Value, Error))
				{
					Applied.Add(MakeShared<FJsonValueString>(TEXT("viz_settings.") + Property->GetName()));
				}
				else
				{
					Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("InvalidValue"), FString::Printf(TEXT("viz_settings.%s: %s"), *VizKey, *Error))));
				}
			}
			continue;
		}
		if (Key.Equals(TEXT("bone_include_list"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("curve_include_list"), ESearchCase::IgnoreCase))
		{
			const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
			if (!Pair.Value->TryGetArray(Names))
			{
				Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("InvalidValue"), Key + TEXT(" must be an array of names."))));
				continue;
			}
			const bool bBones = Key.Equals(TEXT("bone_include_list"), ESearchCase::IgnoreCase);
			FProperty* Property = FindPropertyCaseInsensitive(Model->GetClass(), bBones ? TEXT("BoneIncludeList") : TEXT("CurveIncludeList"));
			Model->PreEditChange(Property);
			if (bBones)
			{
				Model->SetBoneIncludeList(MakeBoneReferences(*Names));
			}
			else
			{
				TArray<FMLDeformerCurveReference> Curves;
				Curves.Reserve(Names->Num());
				for (const TSharedPtr<FJsonValue>& Name : *Names)
				{
					FString CurveName;
					if (Name.IsValid() && Name->TryGetString(CurveName))
					{
						Curves.AddDefaulted_GetRef().CurveName = FName(*CurveName);
					}
				}
				Model->SetCurveIncludeList(Curves);
			}
			if (Property)
			{
				NotifyPropertyChanged(Model, Property);
			}
			Applied.Add(MakeShared<FJsonValueString>(Key));
			continue;
		}
		FProperty* Property = FindPropertyCaseInsensitive(Model->GetClass(), Key);
		if (!Property)
		{
			Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("UnknownProperty"), FString::Printf(TEXT("%s is not a property of %s."), *Key, *Model->GetClass()->GetName()))));
			continue;
		}
		if (IsGeneratedDataProperty(Property))
		{
			Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("ReadOnly"), FString::Printf(TEXT("%s holds generated data and cannot be set."), *Key))));
			continue;
		}
		FString Error;
		if (ImportProperty(Model, Model, Property, Pair.Value, Error))
		{
			Applied.Add(MakeShared<FJsonValueString>(Property->GetName()));
		}
		else
		{
			Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("InvalidValue"), FString::Printf(TEXT("%s: %s"), *Key, *Error))));
		}
	}

	if (Model->GetSkeletalMesh())
	{
		Model->UpdateNumBaseMeshVertices();
		Model->InitVertexMap();
	}
	Asset->MarkPackageDirty();

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("applied"), Applied);
	Result->SetArrayField(TEXT("errors"), Errors);
	Result->SetBoolField(TEXT("success"), Errors.IsEmpty());
	Result->SetObjectField(TEXT("configuration"), ExportObjectSettings(Model));
	return ToJsonString(Result);
}

FMLDeformerEditorModel* UMLDeformerScriptingSubsystem::GetOrOpenEditorModel(UMLDeformerAsset* Asset, FMLDeformerEditorToolkit** OutToolkit)
{
	if (OutToolkit)
	{
		*OutToolkit = nullptr;
	}
	if (!Asset || !GEditor)
	{
		RaiseError(ErrorCode::Failed, TEXT("Asset"), TEXT("The editor is not available."));
		return nullptr;
	}
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	if (!AssetEditorSubsystem)
	{
		RaiseError(ErrorCode::Failed, TEXT("Asset"), TEXT("The asset editor subsystem is not available."));
		return nullptr;
	}
	FMLDeformerEditorToolkit* Toolkit = static_cast<FMLDeformerEditorToolkit*>(AssetEditorSubsystem->FindEditorForAsset(Asset, false));
	if (!Toolkit)
	{
		Toolkit = FMLDeformerTestHelpers::OpenAssetEditor(Asset);
	}
	if (!Toolkit)
	{
		RaiseError(ErrorCode::Failed, TEXT("Asset"), FString::Printf(TEXT("Could not open the ML Deformer asset editor for '%s'."), *Asset->GetPathName()));
		return nullptr;
	}
	FMLDeformerEditorModel* EditorModel = Toolkit->GetActiveModel();
	if (!EditorModel)
	{
		RaiseError(ErrorCode::Failed, TEXT("Asset"), FString::Printf(TEXT("The asset editor for '%s' has no active model."), *Asset->GetPathName()));
		return nullptr;
	}
	if (OutToolkit)
	{
		*OutToolkit = Toolkit;
	}
	return EditorModel;
}

FString UMLDeformerScriptingSubsystem::AddAnimatedBones(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, nullptr);
	if (!EditorModel)
	{
		return FString();
	}
	UMLDeformerModel* Model = Asset->GetModel();
	Model->Modify();
	EditorModel->AddAnimatedBonesToBonesIncludeList();
	FProperty* Property = FindPropertyCaseInsensitive(Model->GetClass(), TEXT("BoneIncludeList"));
	if (Property)
	{
		NotifyPropertyChanged(Model, Property);
	}
	EditorModel->UpdateEditorInputInfo();
	EditorModel->UpdateIsReadyForTrainingState();
	Asset->MarkPackageDirty();

	TArray<TSharedPtr<FJsonValue>> Bones;
	for (const FBoneReference& Bone : Model->GetBoneIncludeList())
	{
		Bones.Add(MakeShared<FJsonValueString>(Bone.BoneName.ToString()));
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("bone_include_list"), Bones);
	Result->SetNumberField(TEXT("num_bones"), Bones.Num());
	Result->SetBoolField(TEXT("is_ready_for_training"), EditorModel->IsReadyForTraining());
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::Validate(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, nullptr);
	if (!EditorModel)
	{
		return FString();
	}
	UMLDeformerModel* Model = Asset->GetModel();
	EditorModel->UpdateEditorInputInfo();
	EditorModel->UpdateIsReadyForTrainingState();

	TArray<TSharedPtr<FJsonValue>> Errors;
	TArray<TSharedPtr<FJsonValue>> Warnings;
	AddErrorIfAny(Errors, TEXT("InputsMissing"), EditorModel->GetInputsErrorText());
	AddErrorIfAny(Warnings, TEXT("BaseAssetChanged"), EditorModel->GetBaseAssetChangedErrorText());
	AddErrorIfAny(Warnings, TEXT("VertexMapChanged"), EditorModel->GetVertexMapChangedErrorText());
	AddErrorIfAny(Errors, TEXT("SkeletalMeshNeedsReimport"), EditorModel->GetSkeletalMeshNeedsReimportErrorText());
	AddErrorIfAny(Warnings, TEXT("TargetAssetChanged"), EditorModel->GetTargetAssetChangedErrorText());
	if (!Model->GetSkeletalMesh())
	{
		Errors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("SkeletalMeshMissing"), TEXT("No skeletal mesh is set."))));
	}

	TArray<TSharedPtr<FJsonValue>> Inputs;
	UMLDeformerGeomCacheModel* GeomCacheModel = Cast<UMLDeformerGeomCacheModel>(Model);
	if (GeomCacheModel)
	{
		const TArray<FMLDeformerGeomCacheTrainingInputAnim>& TrainingInputs = GeomCacheModel->GetTrainingInputAnims();
		for (int32 InputIndex = 0; InputIndex < TrainingInputs.Num(); ++InputIndex)
		{
			const FMLDeformerGeomCacheTrainingInputAnim& Input = TrainingInputs[InputIndex];
			TSharedRef<FJsonObject> InputObject = MakeShared<FJsonObject>();
			InputObject->SetNumberField(TEXT("index"), InputIndex);
			InputObject->SetBoolField(TEXT("enabled"), Input.IsEnabled());
			const UAnimSequence* Anim = Input.GetAnimSequence();
			UGeometryCache* GeomCache = const_cast<UGeometryCache*>(Input.GetGeometryCache());
			InputObject->SetStringField(TEXT("anim_sequence"), Anim ? Anim->GetPathName() : FString());
			InputObject->SetStringField(TEXT("geometry_cache"), GeomCache ? GeomCache->GetPathName() : FString());
			TArray<TSharedPtr<FJsonValue>> InputErrors;
			if (!Anim)
			{
				InputErrors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("AnimSequenceMissing"), TEXT("No animation sequence is set."))));
			}
			if (!GeomCache)
			{
				InputErrors.Add(MakeShared<FJsonValueObject>(MakeErrorObject(TEXT("GeometryCacheMissing"), TEXT("No geometry cache is set."))));
			}
			if (Anim && Model->GetSkeletalMesh())
			{
				AddErrorIfAny(InputErrors, TEXT("IncompatibleSkeleton"), EditorModel->GetIncompatibleSkeletonErrorText(Model->GetSkeletalMesh(), Anim));
			}
			if (GeomCache && Model->GetSkeletalMesh())
			{
				AddErrorIfAny(InputErrors, TEXT("GeometryCacheMismatch"), GetGeomCacheErrorText(Model->GetSkeletalMesh(), GeomCache));
				AddErrorIfAny(InputErrors, TEXT("GeometryCacheMeshMapping"), GetGeomCacheMeshMappingErrorText(Model->GetSkeletalMesh(), GeomCache));
			}
			TArray<TSharedPtr<FJsonValue>> InputWarnings;
			if (GeomCache && Anim)
			{
				AddErrorIfAny(InputWarnings, TEXT("GeometryCacheAnimMismatch"), GetGeomCacheAnimSequenceErrorText(GeomCache, Anim));
			}
			InputObject->SetArrayField(TEXT("errors"), InputErrors);
			InputObject->SetArrayField(TEXT("warnings"), InputWarnings);
			if (Input.IsEnabled())
			{
				for (const TSharedPtr<FJsonValue>& InputWarning : InputWarnings)
				{
					Warnings.Add(InputWarning);
				}
			}
			Inputs.Add(MakeShared<FJsonValueObject>(InputObject));
			if (Input.IsEnabled())
			{
				for (const TSharedPtr<FJsonValue>& InputError : InputErrors)
				{
					Errors.Add(InputError);
				}
			}
		}
	}

	const UMLDeformerInputInfo* InputInfo = EditorModel->GetEditorInputInfo();
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	Result->SetStringField(TEXT("model_class"), Model->GetClass()->GetName());
	Result->SetBoolField(TEXT("is_ready_for_training"), EditorModel->IsReadyForTraining());
	Result->SetBoolField(TEXT("is_trained"), EditorModel->IsTrained());
	Result->SetNumberField(TEXT("num_training_frames"), EditorModel->GetNumTrainingFrames());
	Result->SetNumberField(TEXT("num_input_bones"), InputInfo ? InputInfo->GetNumBones() : 0);
	Result->SetNumberField(TEXT("num_input_curves"), InputInfo ? InputInfo->GetNumCurves() : 0);
	Result->SetNumberField(TEXT("num_bone_include_list"), Model->GetBoneIncludeList().Num());
	Result->SetArrayField(TEXT("errors"), Errors);
	Result->SetArrayField(TEXT("warnings"), Warnings);
	Result->SetArrayField(TEXT("training_inputs"), Inputs);
	if (!EditorModel->IsReadyForTraining() && Errors.IsEmpty())
	{
		Result->SetStringField(TEXT("not_ready_reason"), TEXT("The editor reports the model as not ready although no error text applies; check that the bone include list is not empty and that the geometry caches match the mesh."));
	}
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::RunTrainingNow(UMLDeformerAsset* Asset, bool bSaveAfterTraining)
{
	FMLDeformerEditorToolkit* Toolkit = nullptr;
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, &Toolkit);
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	if (!EditorModel || !Toolkit)
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), TEXT("Could not open the asset editor."));
		return ToJsonString(Result);
	}
	EditorModel->UpdateEditorInputInfo();
	EditorModel->UpdateIsReadyForTrainingState();
	if (!EditorModel->IsReadyForTraining())
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetBoolField(TEXT("training_started"), false);
		Result->SetStringField(TEXT("error"), TEXT("The model is not ready for training. Call Validate for the reasons."));
		return ToJsonString(Result);
	}
	UMLDeformerModel* Model = Asset->GetModel();
	const UMLDeformerMorphModel* MorphModel = Cast<UMLDeformerMorphModel>(Model);
	const int32 NumDeltasBefore = MorphModel ? MorphModel->GetMorphTargetDeltas().Num() : 0;
	const bool bWasTrained = EditorModel->IsTrained();
	const double StartTime = FPlatformTime::Seconds();
	const bool bSuccess = Toolkit->Train(true);
	const double Duration = FPlatformTime::Seconds() - StartTime;
	const bool bIsTrained = EditorModel->IsTrained();
	bool bSaved = false;
	if (bSuccess && bSaveAfterTraining)
	{
		TArray<UPackage*> Packages = { Asset->GetOutermost() };
		bSaved = UEditorLoadingAndSavingUtils::SavePackages(Packages, false);
	}
	Result->SetBoolField(TEXT("success"), bSuccess && bIsTrained);
	Result->SetBoolField(TEXT("training_started"), true);
	Result->SetBoolField(TEXT("toolkit_reported_success"), bSuccess);
	Result->SetBoolField(TEXT("was_trained_before"), bWasTrained);
	Result->SetBoolField(TEXT("is_trained"), bIsTrained);
	Result->SetNumberField(TEXT("duration_seconds"), Duration);
	Result->SetNumberField(TEXT("num_morph_delta_values_before"), NumDeltasBefore);
	Result->SetNumberField(TEXT("num_morph_delta_values_after"), MorphModel ? MorphModel->GetMorphTargetDeltas().Num() : 0);
	Result->SetBoolField(TEXT("saved"), bSaved);
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::Train(UMLDeformerAsset* Asset, bool bSaveAfterTraining)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	return RunTrainingNow(Asset, bSaveAfterTraining);
}

FString UMLDeformerScriptingSubsystem::NewJobId()
{
	// Keep the job table bounded by dropping the oldest finished jobs.
	constexpr int32 MaxJobs = 64;
	while (Jobs.Num() >= MaxJobs)
	{
		FString OldestFinished;
		double OldestEnd = TNumericLimits<double>::Max();
		for (const TPair<FString, FJob>& Pair : Jobs)
		{
			if (Pair.Value.EndTime > 0.0 && Pair.Value.EndTime < OldestEnd)
			{
				OldestEnd = Pair.Value.EndTime;
				OldestFinished = Pair.Key;
			}
		}
		if (OldestFinished.IsEmpty())
		{
			break;
		}
		Jobs.Remove(OldestFinished);
	}
	return FString::Printf(TEXT("job_%d"), NextJobNumber++);
}

FString UMLDeformerScriptingSubsystem::StartTraining(UMLDeformerAsset* Asset, bool bSaveAfterTraining)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	const FString JobId = NewJobId();
	FJob& Job = Jobs.Add(JobId);
	Job.Type = TEXT("training");
	Job.Status = TEXT("Queued");
	Job.Asset = Asset;
	Job.bSaveAfterTraining = bSaveAfterTraining;
	Job.StartTime = FPlatformTime::Seconds();
	Job.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, JobId](float)
	{
		FJob* FoundJob = Jobs.Find(JobId);
		if (!FoundJob)
		{
			return false;
		}
		UMLDeformerAsset* JobAsset = FoundJob->Asset.Get();
		FoundJob->Status = TEXT("Running");
		FoundJob->TickerHandle.Reset();
		if (!JobAsset || !JobAsset->GetModel())
		{
			FoundJob->Status = TEXT("Failed");
			FoundJob->ResultJson = ToJsonString(MakeErrorObject(TEXT("AssetGone"), TEXT("The asset was destroyed before training started.")));
			FoundJob->EndTime = FPlatformTime::Seconds();
			return false;
		}
		const FString ResultJson = RunTrainingNow(JobAsset, FoundJob->bSaveAfterTraining);
		FoundJob = Jobs.Find(JobId);
		if (FoundJob)
		{
			FoundJob->ResultJson = ResultJson;
			FoundJob->Status = ResultJson.Contains(TEXT("\"success\":true")) ? TEXT("Succeeded") : TEXT("Failed");
			FoundJob->EndTime = FPlatformTime::Seconds();
		}
		return false;
	}), 0.0f);
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("job_id"), JobId);
	Result->SetStringField(TEXT("status"), Job.Status);
	Result->SetStringField(TEXT("note"), TEXT("Training runs on the next editor tick and blocks the game thread until it finishes; poll GetJobStatus."));
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::GetJobStatus(const FString& JobId)
{
	const FJob* Job = Jobs.Find(JobId);
	if (!Job)
	{
		RaiseError(ErrorCode::NotFound, TEXT("JobId"), FString::Printf(TEXT("No job with id '%s'."), *JobId));
		return FString();
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("job_id"), JobId);
	Result->SetStringField(TEXT("type"), Job->Type);
	Result->SetStringField(TEXT("status"), Job->Status);
	const double EndTime = Job->EndTime > 0.0 ? Job->EndTime : FPlatformTime::Seconds();
	Result->SetNumberField(TEXT("elapsed_seconds"), EndTime - Job->StartTime);
	if (!Job->ResultJson.IsEmpty())
	{
		TSharedPtr<FJsonObject> ResultObject;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Job->ResultJson);
		if (FJsonSerializer::Deserialize(Reader, ResultObject) && ResultObject.IsValid())
		{
			Result->SetObjectField(TEXT("result"), ResultObject);
		}
		else
		{
			Result->SetStringField(TEXT("result_text"), Job->ResultJson);
		}
	}
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::GetMemoryStats(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	UMLDeformerModel* Model = Asset->GetModel();
	if (!Model)
	{
		return FString();
	}
	Model->UpdateMemoryUsage();
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	Result->SetStringField(TEXT("unit"), TEXT("bytes"));
	Result->SetBoolField(TEXT("is_estimate"), true);
	Result->SetBoolField(TEXT("invalidated"), Model->IsMemUsageInvalidated());
	Result->SetNumberField(TEXT("main_memory_bytes"), static_cast<double>(Model->GetMainMemUsageInBytes()));
	Result->SetNumberField(TEXT("gpu_memory_bytes"), static_cast<double>(Model->GetGPUMemUsageInBytes()));
	Result->SetNumberField(TEXT("cooked_asset_size_bytes"), static_cast<double>(Model->GetCookedAssetSizeInBytes()));
	Result->SetNumberField(TEXT("uncooked_asset_size_bytes"), static_cast<double>(Model->GetEditorAssetSizeInBytes()));
	const UMLDeformerMorphModel* MorphModel = Cast<UMLDeformerMorphModel>(Model);
	if (MorphModel)
	{
		Result->SetNumberField(TEXT("compressed_morph_data_bytes"), static_cast<double>(MorphModel->GetCompressedMorphDataSizeInBytes()));
		Result->SetNumberField(TEXT("uncompressed_morph_data_bytes"), static_cast<double>(MorphModel->GetUncompressedMorphDataSizeInBytes()));
		Result->SetNumberField(TEXT("num_morph_targets"), MorphModel->GetNumMorphTargets(0));
		Result->SetNumberField(TEXT("morph_compression_level"), MorphModel->GetMorphCompressionLevel());
		Result->SetNumberField(TEXT("morph_delta_zero_threshold"), MorphModel->GetMorphDeltaZeroThreshold());
	}
	TSharedPtr<FJsonObject> GPUStats;
	const TSharedRef<TJsonReader<>> GPUReader = TJsonReaderFactory<>::Create(GetGPUMemoryStats(Asset));
	if (FJsonSerializer::Deserialize(GPUReader, GPUStats) && GPUStats)
	{
		Result->SetObjectField(TEXT("gpu_buffers"), GPUStats);
	}
	Result->SetStringField(TEXT("source"), TEXT("UMLDeformerModel::UpdateMemoryUsage, the same provider as the asset editor statistics panel"));
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::GetRuntimeStats(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, nullptr);
	if (!EditorModel)
	{
		return FString();
	}
	const UMLDeformerComponent* Component = EditorModel->FindMLDeformerComponent(ActorID_Test_MLDeformed);
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	if (!Component)
	{
		Result->SetBoolField(TEXT("available"), false);
		Result->SetStringField(TEXT("reason"), TEXT("The asset editor has no test ML Deformer component."));
		return ToJsonString(Result);
	}
	const FMLDeformerPerfCounter& Counter = Component->GetTickPerfCounter();
	Result->SetBoolField(TEXT("available"), Counter.GetNumSamples() > 0);
	Result->SetStringField(TEXT("unit"), TEXT("microseconds"));
	Result->SetStringField(TEXT("scope"), TEXT("UMLDeformerComponent tick of the asset editor's test ML Deformed actor, includes model inference and component work"));
	Result->SetNumberField(TEXT("num_samples"), Counter.GetNumSamples());
	Result->SetNumberField(TEXT("history_size"), Counter.GetHistorySize());
	Result->SetNumberField(TEXT("last_us"), CyclesToMicroseconds(Counter.GetCycles()));
	Result->SetNumberField(TEXT("average_us"), CyclesToMicroseconds(Counter.GetCyclesAverage()));
	Result->SetNumberField(TEXT("min_us"), CyclesToMicroseconds(Counter.GetCyclesMin()));
	Result->SetNumberField(TEXT("max_us"), CyclesToMicroseconds(Counter.GetCyclesMax()));
	Result->SetStringField(TEXT("window"), TEXT("average over the ring history; min and max reset at history block boundaries"));
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::StartRuntimeProfile(UMLDeformerAsset* Asset, const FString& AnimSequencePath, int32 WarmupFrames, int32 SampleFrames)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	if (SampleFrames <= 0 || static_cast<int64>(FMath::Max(0, WarmupFrames)) + SampleFrames > 1000000)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("SampleFrames"), TEXT("SampleFrames must be positive and total warmup plus sample steps cannot exceed 1000000."));
		return FString();
	}
	FMLDeformerEditorToolkit* Toolkit = nullptr;
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, &Toolkit);
	if (!EditorModel || !Toolkit)
	{
		return FString();
	}
	SetTestAnimation(Toolkit, EditorModel, AnimSequencePath);
	for (FMLDeformerEditorActor* Actor : EditorModel->GetEditorActors())
	{
		if (Actor)
		{
			Actor->Pause(true);
		}
	}
	const FString JobId = NewJobId();
	FJob& Job = Jobs.Add(JobId);
	Job.Type = TEXT("runtime_profile");
	Job.Status = TEXT("Running");
	Job.Asset = Asset;
	Job.WarmupFrames = FMath::Max(0, WarmupFrames);
	Job.SampleFrames = SampleFrames;
	Job.StartTime = FPlatformTime::Seconds();
	Job.SamplesMicroseconds.Reserve(SampleFrames);
	Job.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UMLDeformerScriptingSubsystem::TickRuntimeProfile, JobId), 0.0f);
	PushUnthrottledEditor();
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("job_id"), JobId);
	Result->SetStringField(TEXT("status"), Job.Status);
	Result->SetNumberField(TEXT("warmup_frames"), Job.WarmupFrames);
	Result->SetNumberField(TEXT("sample_frames"), SampleFrames);
	return ToJsonString(Result);
}

bool UMLDeformerScriptingSubsystem::TickRuntimeProfile(float DeltaTime, FString JobId)
{
	FJob* Job = Jobs.Find(JobId);
	if (!Job)
	{
		PopUnthrottledEditor();
		return false;
	}
	const auto FailJob = [this, Job](const TCHAR* Code, const TCHAR* Message)
	{
		PopUnthrottledEditor();
		Job->Status = TEXT("Failed");
		Job->ResultJson = ToJsonString(MakeErrorObject(Code, Message));
		Job->EndTime = FPlatformTime::Seconds();
		Job->TickerHandle.Reset();
		return false;
	};
	UMLDeformerAsset* Asset = Job->Asset.Get();
	if (!Asset || !GEditor)
	{
		return FailJob(TEXT("AssetGone"), TEXT("The asset or the editor disappeared during profiling."));
	}
	UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	FMLDeformerEditorToolkit* Toolkit = AssetEditorSubsystem ? static_cast<FMLDeformerEditorToolkit*>(AssetEditorSubsystem->FindEditorForAsset(Asset, false)) : nullptr;
	FMLDeformerEditorModel* EditorModel = Toolkit ? Toolkit->GetActiveModel() : nullptr;
	if (!EditorModel)
	{
		return FailJob(TEXT("EditorClosed"), TEXT("The asset editor was closed during profiling."));
	}
	FMLDeformerEditorActor* TestActor = EditorModel->FindEditorActor(ActorID_Test_MLDeformed);
	UMLDeformerComponent* Component = TestActor ? TestActor->GetMLDeformerComponent() : nullptr;
	USkeletalMeshComponent* SkelMeshComponent = TestActor ? TestActor->GetSkeletalMeshComponent() : nullptr;
	if (!TestActor || !Component || !SkelMeshComponent)
	{
		return FailJob(TEXT("ComponentMissing"), TEXT("The asset editor has no test ML Deformer component to profile."));
	}
	UMLDeformerModel* Model = EditorModel->GetModel();
	if (!Model)
	{
		return FailJob(TEXT("ModelMissing"), TEXT("The asset lost its model during profiling."));
	}

	constexpr float Step = 1.0f / 60.0f;
	constexpr int32 SamplesPerTick = 16;
	const int32 EndFrame = FMath::Min(Job->FramesSeen + SamplesPerTick, Job->WarmupFrames + Job->SampleFrames);
	while (Job->FramesSeen < EndFrame)
	{
		TestActor->SetPlayPosition((Job->FramesSeen + 1) * Step, true);
		SkelMeshComponent->TickAnimation(0.0f, false);
		SkelMeshComponent->RefreshBoneTransforms(nullptr);
		UActorComponent* TickTarget = Component;
		TickTarget->TickComponent(Step, LEVELTICK_All, nullptr);
		++Job->FramesSeen;
		if (Job->FramesSeen > Job->WarmupFrames)
		{
			Job->SamplesMicroseconds.Add(CyclesToMicroseconds(Component->GetTickPerfCounter().GetCycles()));
		}
	}
	if (Job->SamplesMicroseconds.Num() < Job->SampleFrames)
	{
		return true;
	}

	TArray<float> Values;
	Values.Reserve(Job->SamplesMicroseconds.Num());
	double Sum = 0.0;
	double SumSquares = 0.0;
	double MaxValue = 0.0;
	for (double Sample : Job->SamplesMicroseconds)
	{
		Values.Add(static_cast<float>(Sample));
		Sum += Sample;
		SumSquares += Sample * Sample;
		MaxValue = FMath::Max(MaxValue, Sample);
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	Result->SetStringField(TEXT("unit"), TEXT("microseconds"));
	Result->SetStringField(TEXT("scope"), TEXT("UMLDeformerComponent::TickComponent of the asset editor's test ML Deformed actor, sampled at fixed 1/60-second animation positions with playback paused, 16 samples per editor tick; includes model inference and component work, excludes GPU morph application and animation evaluation"));
	Result->SetNumberField(TEXT("animation_step_seconds"), Step);
	Result->SetNumberField(TEXT("samples_per_editor_tick"), SamplesPerTick);
	Result->SetNumberField(TEXT("warmup_frames"), Job->WarmupFrames);
	Result->SetNumberField(TEXT("sample_frames"), Job->SampleFrames);
	Result->SetObjectField(TEXT("tick_time_us"), MakeDistributionObject(Values, Sum, SumSquares, MaxValue));
	Result->SetNumberField(TEXT("min_us"), Values.Num() > 0 ? Values[0] : 0.0);
	Result->SetNumberField(TEXT("wall_seconds"), FPlatformTime::Seconds() - Job->StartTime);
	const UMLDeformerVizSettings* VizSettings = Model->GetVizSettings();
	const UAnimSequence* TestAnim = VizSettings ? VizSettings->GetTestAnimSequence() : nullptr;
	Result->SetStringField(TEXT("test_anim_sequence"), TestAnim ? TestAnim->GetPathName() : FString());
	Job->ResultJson = ToJsonString(Result);
	Job->Status = TEXT("Succeeded");
	Job->EndTime = FPlatformTime::Seconds();
	Job->TickerHandle.Reset();
	PopUnthrottledEditor();
	return false;
}

FString UMLDeformerScriptingSubsystem::RebuildMorphTargets(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	UMLDeformerMorphModel* MorphModel = Cast<UMLDeformerMorphModel>(Asset->GetModel());
	if (!MorphModel)
	{
		RaiseError(ErrorCode::NotSupported, TEXT("Asset"), TEXT("The model is not a morph target based model."));
		return FString();
	}
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, nullptr);
	if (!EditorModel)
	{
		return FString();
	}
	FMLDeformerMorphModelEditorModel* MorphEditorModel = static_cast<FMLDeformerMorphModelEditorModel*>(EditorModel);
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	if (MorphModel->GetMorphTargetDeltas().IsEmpty() || MorphModel->GetNumBaseMeshVerts() <= 0)
	{
		Result->SetBoolField(TEXT("success"), false);
		Result->SetStringField(TEXT("error"), TEXT("The model has no stored morph target deltas to rebuild from; train it first."));
		return ToJsonString(Result);
	}
	const double StartTime = FPlatformTime::Seconds();
	Asset->Modify();
	MorphModel->Modify();
	MorphEditorModel->RebuildEngineMorphTargets();
	MorphModel->UpdateMemoryUsage();
	Asset->MarkPackageDirty();
	Result->SetBoolField(TEXT("success"), true);
	Result->SetNumberField(TEXT("duration_seconds"), FPlatformTime::Seconds() - StartTime);
	Result->SetNumberField(TEXT("num_morph_targets"), MorphModel->GetMorphTargetDeltas().Num() / MorphModel->GetNumBaseMeshVerts());
	Result->SetNumberField(TEXT("compressed_morph_data_bytes"), static_cast<double>(MorphModel->GetCompressedMorphDataSizeInBytes()));
	Result->SetNumberField(TEXT("uncompressed_morph_data_bytes"), static_cast<double>(MorphModel->GetUncompressedMorphDataSizeInBytes()));
	Result->SetNumberField(TEXT("gpu_memory_bytes"), static_cast<double>(MorphModel->GetGPUMemUsageInBytes()));
	Result->SetNumberField(TEXT("morph_compression_level"), MorphModel->GetMorphCompressionLevel());
	Result->SetNumberField(TEXT("morph_delta_zero_threshold"), MorphModel->GetMorphDeltaZeroThreshold());
	Result->SetNumberField(TEXT("max_morph_target_error_units"), MorphModel->GetMaxMorphTargetErrorInUnits());
	Result->SetNumberField(TEXT("num_morph_target_error_entries"), MorphModel->GetMorphTargetErrorOrder().Num());
	Result->SetBoolField(TEXT("retrained"), false);
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::EvaluateAgainstGroundTruth(UMLDeformerAsset* Asset, const FString& AnimSequencePath, const FString& GeometryCachePath, int32 StartFrame, int32 EndFrame, int32 MaxOutliers)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	UMLDeformerGeomCacheModel* GeomCacheModel = Cast<UMLDeformerGeomCacheModel>(Asset->GetModel());
	UMLDeformerMorphModel* MorphModel = Cast<UMLDeformerMorphModel>(Asset->GetModel());
	if (!GeomCacheModel || !MorphModel)
	{
		RaiseError(ErrorCode::NotSupported, TEXT("Asset"), TEXT("Evaluation supports morph target based models with geometry cache training data."));
		return FString();
	}
	if (!MorphModel->IsTrained() || MorphModel->GetMorphTargetDeltas().IsEmpty())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Asset"), TEXT("The model is not trained."));
		return FString();
	}
	UAnimSequence* Anim = LoadObject<UAnimSequence>(nullptr, *AnimSequencePath);
	UGeometryCache* GeomCache = LoadObject<UGeometryCache>(nullptr, *GeometryCachePath);
	if (!Anim || !GeomCache)
	{
		RaiseError(ErrorCode::NotFound, TEXT("AnimSequencePath"), TEXT("The animation sequence or geometry cache could not be loaded."));
		return FString();
	}
	if (EndFrame < StartFrame || StartFrame < 0)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("StartFrame"), TEXT("The frame range is invalid."));
		return FString();
	}
	const int32 NumBaseVerts = MorphModel->GetNumBaseMeshVerts();
	const int32 NumFrames = EndFrame - StartFrame + 1;
	constexpr int64 MaxSamples = 50000000;
	if (NumBaseVerts <= 0 || static_cast<int64>(NumFrames) * NumBaseVerts > MaxSamples)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("EndFrame"), FString::Printf(TEXT("The range covers %lld vertex samples; evaluate at most %lld per call."), static_cast<int64>(NumFrames) * NumBaseVerts, MaxSamples));
		return FString();
	}
	FMLDeformerEditorToolkit* Toolkit = nullptr;
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, &Toolkit);
	if (!EditorModel || !Toolkit)
	{
		return FString();
	}

	// Rebuilding first makes the stored deltas match the runtime weights, including Detail Pose residual morphs that are stripped on save.
	static_cast<FMLDeformerMorphModelEditorModel*>(EditorModel)->RebuildEngineMorphTargets();

	// The preview animation is switched first, because that resynchronizes the editor model and must not see the temporary input.
	UAnimSequence* PreviousTestAnim = SetTestAnimation(Toolkit, EditorModel, AnimSequencePath);
	FMLDeformerEditorActor* TestActor = EditorModel->FindEditorActor(ActorID_Test_MLDeformed);
	UMLDeformerComponent* MLComponent = TestActor ? TestActor->GetMLDeformerComponent() : nullptr;
	USkeletalMeshComponent* SkelMeshComponent = TestActor ? TestActor->GetSkeletalMeshComponent() : nullptr;
	UMLDeformerMorphModelInstance* ModelInstance = MLComponent ? Cast<UMLDeformerMorphModelInstance>(MLComponent->GetModelInstance()) : nullptr;

	// The sampler works on a training input, so the evaluation pair is added as a temporary input that is removed afterwards and never saved.
	TArray<FMLDeformerGeomCacheTrainingInputAnim>& Inputs = GeomCacheModel->GetTrainingInputAnims();
	const int32 TempIndex = Inputs.AddDefaulted();
	Inputs[TempIndex].SetAnimSequence(Anim);
	Inputs[TempIndex].SetGeometryCache(GeomCache);
	Inputs[TempIndex].SetEnabled(true);
	TSharedPtr<FMLDeformerSampler> Sampler = EditorModel->CreateSamplerObject();
	if (Sampler.IsValid())
	{
		Sampler->Init(EditorModel, TempIndex);
	}

	const TArray<FVector3f>& Deltas = MorphModel->GetMorphTargetDeltas();
	const int32 NumMorphTargets = Deltas.Num() / NumBaseVerts;
	const int32 OutlierLimit = FMath::Clamp(MaxOutliers, 0, 1000);
	TArray<float> ErrorLengths;
	TArray<float> LinearSkinErrorLengths;
	TArray<float> CorrectionLengths;
	ErrorLengths.Reserve(NumFrames * NumBaseVerts);
	LinearSkinErrorLengths.Reserve(NumFrames * NumBaseVerts);
	CorrectionLengths.Reserve(NumFrames * NumBaseVerts);
	TArray<FVector3f> Predicted;
	Predicted.SetNumZeroed(NumBaseVerts);
	TArray<FOutlierRecord> Outliers;
	Outliers.Reserve(OutlierLimit + 1);
	TArray<TSharedPtr<FJsonValue>> PerFrame;
	double ErrorSum = 0.0;
	double ErrorSumSquares = 0.0;
	double ErrorMax = 0.0;
	double LinearSum = 0.0;
	double LinearSumSquares = 0.0;
	double LinearMax = 0.0;
	double CorrectionSum = 0.0;
	double CorrectionSumSquares = 0.0;
	double CorrectionMax = 0.0;
	int32 NumNonFinite = 0;
	int32 FramesEvaluated = 0;
	int32 WorstFrame = INDEX_NONE;
	double WorstFrameMean = -1.0;
	FString EvaluationError;

	if (!Sampler.IsValid())
	{
		EvaluationError = TEXT("The editor model could not create a sampler.");
	}
	else if (!TestActor || !MLComponent || !SkelMeshComponent || !ModelInstance)
	{
		EvaluationError = TEXT("The asset editor's test actor has no morph model instance; the model cannot be evaluated at runtime.");
	}
	else if (NumMorphTargets <= 0)
	{
		EvaluationError = TEXT("The model has no morph targets.");
	}
	else
	{
		FScopedSlowTask SlowTask(static_cast<float>(NumFrames), NSLOCTEXT("MLDeformerScripting", "Evaluating", "Evaluating ML Deformer against ground truth"));
		SlowTask.MakeDialog(false);
		for (int32 Frame = StartFrame; Frame <= EndFrame; ++Frame)
		{
			SlowTask.EnterProgressFrame(1.0f);
			Sampler->Sample(Frame);
			const TArray<float>& GroundTruthDeltas = Sampler->GetVertexDeltas();
			if (GroundTruthDeltas.Num() != NumBaseVerts * 3)
			{
				EvaluationError = FString::Printf(TEXT("The sampler returned %d delta values for %d base vertices at frame %d."), GroundTruthDeltas.Num(), NumBaseVerts, Frame);
				break;
			}
			PoseTestActor(EditorModel, Frame);
			const FExternalMorphSetWeights* WeightData = ModelInstance->FindWeightData(SkelMeshComponent->GetPredictedLODLevel());
			if (!WeightData || WeightData->Weights.Num() < NumMorphTargets)
			{
				EvaluationError = FString::Printf(TEXT("The model instance exposes %d morph weights but the model stores %d morph targets."), WeightData ? WeightData->Weights.Num() : 0, NumMorphTargets);
				break;
			}
			FMemory::Memzero(Predicted.GetData(), Predicted.Num() * sizeof(FVector3f));
			for (int32 MorphIndex = 0; MorphIndex < NumMorphTargets; ++MorphIndex)
			{
				const float Weight = WeightData->Weights[MorphIndex];
				if (FMath::IsNearlyZero(Weight))
				{
					continue;
				}
				const FVector3f* MorphDeltas = Deltas.GetData() + MorphIndex * NumBaseVerts;
				for (int32 VertexIndex = 0; VertexIndex < NumBaseVerts; ++VertexIndex)
				{
					Predicted[VertexIndex] += MorphDeltas[VertexIndex] * Weight;
				}
			}
			double FrameErrorSum = 0.0;
			for (int32 VertexIndex = 0; VertexIndex < NumBaseVerts; ++VertexIndex)
			{
				const FVector3f GroundTruth(GroundTruthDeltas[VertexIndex * 3], GroundTruthDeltas[VertexIndex * 3 + 1], GroundTruthDeltas[VertexIndex * 3 + 2]);
				const FVector3f& Prediction = Predicted[VertexIndex];
				if (GroundTruth.ContainsNaN() || Prediction.ContainsNaN())
				{
					++NumNonFinite;
					continue;
				}
				const float Error = (Prediction - GroundTruth).Length();
				const float LinearError = GroundTruth.Length();
				const float Correction = Prediction.Length();
				ErrorLengths.Add(Error);
				LinearSkinErrorLengths.Add(LinearError);
				CorrectionLengths.Add(Correction);
				ErrorSum += Error;
				ErrorSumSquares += Error * Error;
				ErrorMax = FMath::Max(ErrorMax, static_cast<double>(Error));
				LinearSum += LinearError;
				LinearSumSquares += LinearError * LinearError;
				LinearMax = FMath::Max(LinearMax, static_cast<double>(LinearError));
				CorrectionSum += Correction;
				CorrectionSumSquares += Correction * Correction;
				CorrectionMax = FMath::Max(CorrectionMax, static_cast<double>(Correction));
				FrameErrorSum += Error;
				if (OutlierLimit > 0 && (Outliers.Num() < OutlierLimit || Error > Outliers.Last().Error))
				{
					FOutlierRecord Record;
					Record.Frame = Frame;
					Record.Vertex = VertexIndex;
					Record.Error = Error;
					Record.GroundTruthLength = LinearError;
					Record.PredictedLength = Correction;
					int32 InsertIndex = 0;
					while (InsertIndex < Outliers.Num() && Outliers[InsertIndex].Error >= Error)
					{
						++InsertIndex;
					}
					Outliers.Insert(Record, InsertIndex);
					if (Outliers.Num() > OutlierLimit)
					{
						Outliers.Pop();
					}
				}
			}
			const double FrameMean = FrameErrorSum / NumBaseVerts;
			if (FrameMean > WorstFrameMean)
			{
				WorstFrameMean = FrameMean;
				WorstFrame = Frame;
			}
			TSharedRef<FJsonObject> FrameObject = MakeShared<FJsonObject>();
			FrameObject->SetNumberField(TEXT("frame"), Frame);
			FrameObject->SetNumberField(TEXT("mean_error"), FrameMean);
			PerFrame.Add(MakeShared<FJsonValueObject>(FrameObject));
			++FramesEvaluated;
		}
	}

	// Restore the asset state the evaluation changed: drop the temporary input, resynchronize the editor model, restore the preview animation.
	Sampler.Reset();
	if (Inputs.IsValidIndex(TempIndex) && Inputs[TempIndex].GetAnimSequence() == Anim && Inputs[TempIndex].GetGeometryCache() == GeomCache)
	{
		Inputs.RemoveAt(TempIndex);
	}
	EditorModel->TriggerInputAssetChanged(true);
	if (PreviousTestAnim)
	{
		SetTestAnimation(Toolkit, EditorModel, PreviousTestAnim->GetPathName());
	}

	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("asset"), Asset->GetPathName());
	Result->SetStringField(TEXT("model_class"), MorphModel->GetClass()->GetName());
	Result->SetStringField(TEXT("anim_sequence"), Anim->GetPathName());
	Result->SetStringField(TEXT("ground_truth"), GeomCache->GetPathName());
	Result->SetNumberField(TEXT("start_frame"), StartFrame);
	Result->SetNumberField(TEXT("end_frame"), EndFrame);
	Result->SetNumberField(TEXT("frames_evaluated"), FramesEvaluated);
	Result->SetNumberField(TEXT("num_vertices"), NumBaseVerts);
	Result->SetNumberField(TEXT("num_morph_targets"), NumMorphTargets);
	Result->SetNumberField(TEXT("samples"), ErrorLengths.Num());
	Result->SetNumberField(TEXT("non_finite_samples"), NumNonFinite);
	const int64 PossibleSamples = static_cast<int64>(FramesEvaluated) * NumBaseVerts;
	Result->SetNumberField(TEXT("coverage"), PossibleSamples > 0 ? static_cast<double>(ErrorLengths.Num()) / static_cast<double>(PossibleSamples) : 0.0);
	Result->SetStringField(TEXT("unit"), TEXT("centimeters"));
	Result->SetStringField(TEXT("stage"), TEXT("CPU reconstruction of the runtime morph weights (from the editor's test ML Deformer component, including clamping and Detail Pose blending with sequential frame order) applied to the uncompressed stored morph deltas, compared with the sampler's ground truth deltas in the model's training delta space; GPU morph compression is not included"));
	Result->SetStringField(TEXT("linear_skinning_error_definition"), TEXT("length of the ground truth delta, the error of plain linear skinning"));
	Result->SetObjectField(TEXT("ml_error"), MakeDistributionObject(ErrorLengths, ErrorSum, ErrorSumSquares, ErrorMax));
	Result->SetObjectField(TEXT("linear_skinning_error"), MakeDistributionObject(LinearSkinErrorLengths, LinearSum, LinearSumSquares, LinearMax));
	Result->SetObjectField(TEXT("correction_magnitude"), MakeDistributionObject(CorrectionLengths, CorrectionSum, CorrectionSumSquares, CorrectionMax));
	if (ErrorLengths.Num() > 0 && LinearSum > 0.0)
	{
		Result->SetNumberField(TEXT("ml_to_linear_mean_error_ratio"), (ErrorSum / ErrorLengths.Num()) / (LinearSum / LinearSkinErrorLengths.Num()));
	}
	Result->SetNumberField(TEXT("worst_frame"), WorstFrame);
	Result->SetNumberField(TEXT("worst_frame_mean_error"), WorstFrameMean);
	TArray<TSharedPtr<FJsonValue>> OutlierArray;
	OutlierArray.Reserve(Outliers.Num());
	for (const FOutlierRecord& Record : Outliers)
	{
		TSharedRef<FJsonObject> OutlierObject = MakeShared<FJsonObject>();
		OutlierObject->SetNumberField(TEXT("frame"), Record.Frame);
		OutlierObject->SetNumberField(TEXT("vertex"), Record.Vertex);
		OutlierObject->SetNumberField(TEXT("error"), Record.Error);
		OutlierObject->SetNumberField(TEXT("ground_truth_length"), Record.GroundTruthLength);
		OutlierObject->SetNumberField(TEXT("predicted_length"), Record.PredictedLength);
		OutlierArray.Add(MakeShared<FJsonValueObject>(OutlierObject));
	}
	Result->SetArrayField(TEXT("outliers"), OutlierArray);
	Result->SetArrayField(TEXT("per_frame_mean_error"), PerFrame);
	Result->SetBoolField(TEXT("success"), EvaluationError.IsEmpty() && FramesEvaluated > 0);
	if (!EvaluationError.IsEmpty())
	{
		Result->SetStringField(TEXT("error"), EvaluationError);
	}
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::GetDeformerGraph(UMLDeformerAsset* Asset)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	const UMLDeformerVizSettings* VizSettings = Asset->GetModel()->GetVizSettings();
	const UMeshDeformer* Graph = VizSettings ? VizSettings->GetDeformerGraph() : nullptr;
	return Graph ? Graph->GetPathName() : FString();
}

bool UMLDeformerScriptingSubsystem::SetDeformerGraph(UMLDeformerAsset* Asset, const FString& DeformerGraphPath)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return false;
	}
	UMLDeformerModel* Model = Asset->GetModel();
	UMLDeformerVizSettings* VizSettings = Model->GetVizSettings();
	if (!VizSettings)
	{
		RaiseError(ErrorCode::NotSupported, TEXT("Asset"), TEXT("The model has no visualization settings."));
		return false;
	}
	UMeshDeformer* Graph = nullptr;
	if (!DeformerGraphPath.IsEmpty())
	{
		Graph = LoadObject<UMeshDeformer>(nullptr, *DeformerGraphPath);
		if (!Graph)
		{
			RaiseError(ErrorCode::NotFound, TEXT("DeformerGraphPath"), FString::Printf(TEXT("No mesh deformer asset at '%s'."), *DeformerGraphPath));
			return false;
		}
	}
	FProperty* Property = FindPropertyCaseInsensitive(VizSettings->GetClass(), TEXT("DeformerGraph"));
	Asset->Modify();
	VizSettings->Modify();
	VizSettings->PreEditChange(Property);
	VizSettings->SetDeformerGraph(Graph);
	if (Property)
	{
		NotifyPropertyChanged(Model, Property);
	}
	Asset->MarkPackageDirty();
	return true;
}

FString UMLDeformerScriptingSubsystem::ReadDeformedMesh(USkeletalMeshComponent* Component, const FString& OutputFilePath)
{
	if (!Component)
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Component"), TEXT("Component is null."));
		return FString();
	}
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	TArray<FVector3f> Tangents;
	FString Error;
	const int32 LODIndex = Component->GetPredictedLODLevel();
	// GPU skinning and deformer output only refresh when the component is drawn. The readback is synchronous, so a stale component
	// is reported as such and the editor viewports are invalidated so that the next call after a tick sees a fresh frame.
	const bool bWasRecentlyRendered = Component->WasRecentlyRendered(0.5f);
	if (!bWasRecentlyRendered && GEditor)
	{
		GEditor->RedrawAllViewports(false);
	}
	const bool bSuccess = ReadbackDeformerOutput(Component, LODIndex, Positions, Normals, Tangents, Error);
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("component"), Component->GetPathName());
	Result->SetNumberField(TEXT("lod"), LODIndex);
	Result->SetBoolField(TEXT("success"), bSuccess);
	Result->SetStringField(TEXT("stage"), TEXT("GPU deformer graph output buffers (positions and packed tangents) of the last rendered frame, read back from the render thread"));
	Result->SetStringField(TEXT("mesh_deformer"), Component->GetMeshDeformerInstance() ? TEXT("active") : TEXT("none"));
	Result->SetBoolField(TEXT("was_recently_rendered"), bWasRecentlyRendered);
	if (!bWasRecentlyRendered)
	{
		Result->SetStringField(TEXT("hint"), TEXT("The component was not drawn recently, so skinning and deformer output may be stale. Frame the actor in a realtime level viewport, let the editor tick, and read again."));
	}
	Result->SetNumberField(TEXT("last_render_time"), Component->GetLastRenderTime());
	if (!bSuccess)
	{
		Result->SetStringField(TEXT("error"), Error);
		return ToJsonString(Result);
	}
	Result->SetObjectField(TEXT("positions"), SummarizeVectors(Positions, false));
	Result->SetObjectField(TEXT("normals"), SummarizeVectors(Normals, true));
	Result->SetObjectField(TEXT("tangents"), SummarizeVectors(Tangents, true));
	int32 NumUnitNormals = 0;
	for (const FVector3f& Normal : Normals)
	{
		if (FMath::Abs(Normal.Length() - 1.0f) < 0.02f)
		{
			++NumUnitNormals;
		}
	}
	Result->SetNumberField(TEXT("unit_length_normals"), NumUnitNormals);
	if (!OutputFilePath.IsEmpty())
	{
		const bool bWritten = WriteVectorsToFile(OutputFilePath, Positions, Normals, Tangents);
		Result->SetBoolField(TEXT("file_written"), bWritten);
		Result->SetStringField(TEXT("file"), OutputFilePath);
		Result->SetStringField(TEXT("file_format"), TEXT("int32 magic 0x4D4C4431, int32 counts for positions, normals, tangents, then float32 xyz triplets in that order"));
	}
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::ReadPreviewDeformedMesh(UMLDeformerAsset* Asset, const FString& AnimSequencePath, int32 Frame, const FString& OutputFilePath)
{
	if (!ValidateAsset(Asset, TEXT("Asset")))
	{
		return FString();
	}
	FMLDeformerEditorToolkit* Toolkit = nullptr;
	FMLDeformerEditorModel* EditorModel = GetOrOpenEditorModel(Asset, &Toolkit);
	if (!EditorModel || !Toolkit)
	{
		return FString();
	}
	SetTestAnimation(Toolkit, EditorModel, AnimSequencePath);
	EditorModel->SetTestFrame(Frame, false);
	// Only a rendering viewport runs the deformer graph, so the asset editor is brought to the front before posing.
	Toolkit->BringToolkitToFront();
	PoseTestActor(EditorModel, Frame);
	FMLDeformerEditorActor* TestActor = EditorModel->FindEditorActor(ActorID_Test_MLDeformed);
	USkeletalMeshComponent* Component = TestActor ? TestActor->GetSkeletalMeshComponent() : nullptr;
	if (!Component)
	{
		RaiseError(ErrorCode::Failed, TEXT("Asset"), TEXT("The asset editor has no ML Deformed test actor."));
		return FString();
	}
	TSharedPtr<FJsonObject> Result;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(StartDeformedMeshReadback(Component, OutputFilePath));
	if (FJsonSerializer::Deserialize(Reader, Result) && Result)
	{
		FJob* Job = Jobs.Find(Result->GetStringField(TEXT("job_id")));
		if (Job)
		{
			Job->Asset = Asset;
			Job->Frame = Frame;
		}
		Result->SetNumberField(TEXT("frame"), Frame);
		return ToJsonString(Result.ToSharedRef());
	}
	return FString();
}

FString UMLDeformerScriptingSubsystem::StartDeformedMeshReadback(USkeletalMeshComponent* Component, const FString& OutputFilePath)
{
	if (!Component || !Component->IsRegistered())
	{
		RaiseError(ErrorCode::InvalidArgument, TEXT("Component"), TEXT("A registered skeletal mesh component is required."));
		return FString();
	}
	Component->MarkRenderDynamicDataDirty();
	if (GEditor)
	{
		GEditor->RedrawAllViewports(false);
	}
	// The deformer graph runs when the preview viewport renders, so the readback is deferred until frames have been drawn.
	const FString JobId = NewJobId();
	FJob& Job = Jobs.Add(JobId);
	Job.Type = TEXT("component_readback");
	Job.Status = TEXT("Running");
	Job.StartTime = FPlatformTime::Seconds();
	Job.PoseFrameCounter = GFrameCounter;
	const TWeakObjectPtr<USkeletalMeshComponent> WeakComponent = Component;
	const FString FilePath = OutputFilePath;
	Job.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, JobId, WeakComponent, FilePath](float)
	{
		FJob* FoundJob = Jobs.Find(JobId);
		if (!FoundJob)
		{
			PopUnthrottledEditor();
			return false;
		}
		++FoundJob->FramesSeen;
		if (FoundJob->FramesSeen < 3)
		{
			return true;
		}
		USkeletalMeshComponent* TickComponent = WeakComponent.Get();
		if (!TickComponent)
		{
			FoundJob->Status = TEXT("Failed");
			FoundJob->ResultJson = ToJsonString(MakeErrorObject(TEXT("ComponentMissing"), TEXT("The preview component disappeared.")));
			FoundJob->EndTime = FPlatformTime::Seconds();
			FoundJob->TickerHandle.Reset();
			PopUnthrottledEditor();
			return false;
		}
		UMLDeformerAsset* PreviewAsset = FoundJob->Asset.Get();
		if (PreviewAsset && !FoundJob->bPreviewPoseApplied)
		{
			FMLDeformerEditorModel* PreviewModel = GetOrOpenEditorModel(PreviewAsset, nullptr);
			if (!PreviewModel)
			{
				FoundJob->Status = TEXT("Failed");
				FoundJob->ResultJson = ToJsonString(MakeErrorObject(TEXT("EditorClosed"), TEXT("The preview model is unavailable.")));
				FoundJob->EndTime = FPlatformTime::Seconds();
				FoundJob->TickerHandle.Reset();
				PopUnthrottledEditor();
				return false;
			}
			PoseTestActor(PreviewModel, FoundJob->Frame);
			FoundJob->bPreviewPoseApplied = true;
			FoundJob->PoseFrameCounter = GFrameCounter;
			return true;
		}
		// The render stamp is compared against a baseline taken two frames after posing, so draws issued in the pose frame cannot count.
		if (GFrameCounter < FoundJob->PoseFrameCounter + 2)
		{
			return true;
		}
		if (!FoundJob->bRenderStampSettled)
		{
			FoundJob->RenderStampBaseline = TickComponent->GetLastRenderTime();
			FoundJob->bRenderStampSettled = true;
			return true;
		}
		const float LastRenderTime = TickComponent->GetLastRenderTime();
		const bool bRenderedAfterPose = LastRenderTime > FoundJob->RenderStampBaseline;
		if (!bRenderedAfterPose)
		{
			if (FPlatformTime::Seconds() - FoundJob->StartTime < 10.0)
			{
				return true;
			}
			FoundJob->Status = TEXT("Failed");
			FoundJob->ResultJson = ToJsonString(MakeErrorObject(TEXT("ViewportNotRendered"), TEXT("The component did not render after the pose was applied, so the GPU output would be stale. Keep the asset editor visible with realtime rendering enabled and retry.")));
			FoundJob->EndTime = FPlatformTime::Seconds();
			FoundJob->TickerHandle.Reset();
			PopUnthrottledEditor();
			return false;
		}
		FString ResultJson = ReadDeformedMesh(TickComponent, FilePath);
		FoundJob = Jobs.Find(JobId);
		if (FoundJob)
		{
			const bool bSucceeded = ResultJson.Contains(TEXT("\"success\":true"));
			if (bSucceeded)
			{
				TSharedPtr<FJsonObject> ResultObject;
				const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResultJson);
				if (FJsonSerializer::Deserialize(Reader, ResultObject) && ResultObject.IsValid())
				{
					ResultObject->SetBoolField(TEXT("rendered_after_pose"), true);
					ResultObject->SetNumberField(TEXT("animation_position_seconds"), TickComponent->GetPosition());
					ResultObject->SetBoolField(TEXT("preview_pose_reapplied"), FoundJob->bPreviewPoseApplied);
					ResultObject->SetNumberField(TEXT("render_stamp_after_pose"), LastRenderTime);
					ResultObject->SetNumberField(TEXT("render_stamp_baseline"), FoundJob->RenderStampBaseline);
					ResultJson = ToJsonString(ResultObject.ToSharedRef());
				}
			}
			if (!bSucceeded && FPlatformTime::Seconds() - FoundJob->StartTime < 10.0)
			{
				return true;
			}
			FoundJob->ResultJson = ResultJson;
			FoundJob->Status = bSucceeded ? TEXT("Succeeded") : TEXT("Failed");
			FoundJob->EndTime = FPlatformTime::Seconds();
			FoundJob->TickerHandle.Reset();
		}
		PopUnthrottledEditor();
		return false;
	}), 0.0f);
	PushUnthrottledEditor();
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("job_id"), JobId);
	Result->SetStringField(TEXT("status"), Job.Status);
	Result->SetStringField(TEXT("note"), TEXT("The preview viewport must render for the deformer graph to run; poll GetJobStatus. The job fails after 10 seconds without a render after the pose or without deformer output."));
	return ToJsonString(Result);
}

FString UMLDeformerScriptingSubsystem::ReadGroundTruthPositions(
	UMLDeformerAsset* Asset,
	const FString& GeometryCachePath,
	int32 Frame,
	const FString& OutputFilePath)
{
	UMLDeformerModel* Model = Asset ? Asset->GetModel() : nullptr;
	UGeometryCache* Cache = LoadObject<UGeometryCache>(nullptr, *GeometryCachePath);
	if (!Model || !Cache || Frame < 0 || OutputFilePath.IsEmpty())
	{
		return ToJsonString(MakeErrorObject(TEXT("InvalidArgument"), TEXT("An asset, geometry cache, nonnegative frame and output path are required.")));
	}
	USkeletalMesh* Mesh = Model->GetSkeletalMesh();
	if (!Mesh)
	{
		return ToJsonString(MakeErrorObject(TEXT("InvalidArgument"), TEXT("The model has no skeletal mesh.")));
	}
	TArray<FMLDeformerGeomCacheMeshMapping> Mappings;
	TArray<FString> FailedMeshes;
	TArray<FString> MismatchedMeshes;
	GenerateGeomCacheMeshMappings(Mesh, Cache, Mappings, FailedMeshes, MismatchedMeshes, true);
	const TArray<int32>& VertexMap = Model->GetVertexMap();
	TArray<FVector3f> ImportedPositions;
	ImportedPositions.SetNumZeroed(Model->GetNumBaseMeshVerts());
	TBitArray<> ValidImportedVertices(false, ImportedPositions.Num());
	for (const FMLDeformerGeomCacheMeshMapping& Mapping : Mappings)
	{
		UGeometryCacheTrack* Track = Cache->Tracks.IsValidIndex(Mapping.TrackIndex) ? Cache->Tracks[Mapping.TrackIndex].Get() : nullptr;
		FGeometryCacheMeshData MeshData;
		if (!Track || !Track->GetMeshDataAtSampleIndex(Frame, MeshData))
		{
			continue;
		}
		for (int32 VertexIndex = 0; VertexIndex < Mapping.SkelMeshToTrackVertexMap.Num(); ++VertexIndex)
		{
			const int32 TrackVertex = Mapping.SkelMeshToTrackVertexMap[VertexIndex];
			if (!MeshData.Positions.IsValidIndex(TrackVertex) || !Mapping.ImportedVertexToRenderVertexMap.IsValidIndex(VertexIndex))
			{
				continue;
			}
			const int32 RenderVertex = Mapping.ImportedVertexToRenderVertexMap[VertexIndex];
			if (!VertexMap.IsValidIndex(RenderVertex))
			{
				continue;
			}
			const int32 ImportedVertex = VertexMap[RenderVertex];
			if (!ImportedPositions.IsValidIndex(ImportedVertex))
			{
				continue;
			}
			const FVector3f Position(Model->GetAlignmentTransform().TransformPosition(FVector(MeshData.Positions[TrackVertex])));
			if (!Position.ContainsNaN())
			{
				ImportedPositions[ImportedVertex] = Position;
				ValidImportedVertices[ImportedVertex] = true;
			}
		}
	}
	TArray<FVector3f> Positions;
	Positions.SetNumZeroed(VertexMap.Num());
	int32 NumValid = 0;
	for (int32 RenderVertex = 0; RenderVertex < VertexMap.Num(); ++RenderVertex)
	{
		const int32 ImportedVertex = VertexMap[RenderVertex];
		if (ImportedPositions.IsValidIndex(ImportedVertex) && ValidImportedVertices[ImportedVertex])
		{
			Positions[RenderVertex] = ImportedPositions[ImportedVertex];
			++NumValid;
		}
	}
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	const bool bComplete = !Positions.IsEmpty() && NumValid == Positions.Num() && FailedMeshes.IsEmpty() && MismatchedMeshes.IsEmpty();
	const TArray<FVector3f> EmptyVectors;
	const bool bWritten = bComplete && WriteVectorsToFile(OutputFilePath, Positions, EmptyVectors, EmptyVectors);
	Result->SetBoolField(TEXT("success"), bWritten);
	Result->SetNumberField(TEXT("frame"), Frame);
	Result->SetNumberField(TEXT("coverage"), Positions.IsEmpty() ? 0.0 : static_cast<double>(NumValid) / Positions.Num());
	Result->SetNumberField(TEXT("num_render_vertices"), Positions.Num());
	Result->SetStringField(TEXT("coordinate_space"), TEXT("Aligned skeletal mesh component space, centimeters, LOD0 render vertex order"));
	Result->SetStringField(TEXT("file"), OutputFilePath);
	Result->SetBoolField(TEXT("file_written"), bWritten);
	if (!bComplete)
	{
		Result->SetStringField(TEXT("error"), TEXT("The cache did not provide complete finite ground truth for this mesh and frame."));
	}
	return ToJsonString(Result);
}
