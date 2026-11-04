// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorToolsetHelpers.h"

#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "BlueprintEditorLibrary.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Blueprint.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "InterchangeGenericAssetsPipeline.h"
#include "InterchangeGenericMaterialPipeline.h"
#include "InterchangeGenericTexturePipeline.h"
#include "InterchangeManager.h"
#include "InterchangeProjectSettings.h"
#include "InterchangeTranslatorBase.h"
#include "Internationalization/Regex.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "SubobjectData.h"
#include "SubobjectDataBlueprintFunctionLibrary.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

namespace UE::EditorToolset
{
	namespace
	{
		// --- Local helpers for SetActorTransform/AddComponent/DiffActors/CanonicalActorStateJson.
		// These duplicate a few small pieces of UActorToolset for the same reason as above.

		ETeleportType ToTeleportType(bool bTeleport)
		{
			return bTeleport ? ETeleportType::TeleportPhysics : ETeleportType::None;
		}

		bool RequireBlueprintCompiles(UBlueprint* Blueprint)
		{
			if (UBlueprintEditorLibrary::CompileBlueprint(Blueprint))
			{
				return true;
			}
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("Blueprint '%s' failed to compile."), *Blueprint->GetName()));
			return false;
		}

		void GatherSubobjectHandles(AActor* Actor, TArray<FSubobjectDataHandle>& OutHandles)
		{
			OutHandles.Reset();
			if (USubobjectDataSubsystem* Subsystem = USubobjectDataSubsystem::Get())
			{
				Subsystem->GatherSubobjectData(Actor, OutHandles);
			}
		}

		UObject* GetDefaultObjectForBlueprint(UBlueprint* Blueprint)
		{
			return (Blueprint && Blueprint->GeneratedClass) ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
		}

		// Mirrors UActorToolset::GetRootComponent's blueprint-CDO fallback: a bare AActor's root
		// component pointer is set directly, but a Blueprint's CDO only has its root discoverable
		// via the SubobjectDataSubsystem.
		USceneComponent* ResolveRootComponent(AActor* Actor)
		{
			if (USceneComponent* Root = Actor->GetRootComponent())
			{
				return Root;
			}
			TArray<FSubobjectDataHandle> Handles;
			GatherSubobjectHandles(Actor, Handles);
			for (const FSubobjectDataHandle& Handle : Handles)
			{
				const FSubobjectData* Data = Handle.GetData();
				if (Data && Data->IsRootComponent())
				{
					return const_cast<USceneComponent*>(
						Cast<USceneComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data)));
				}
			}
			return nullptr;
		}

		// Mirrors UActorToolset::GetComponents(Actor, nullptr) (i.e. every component, no type
		// filter), which is all CanonicalActorStateJson needs.
		TArray<UActorComponent*> EnumerateAllComponents(AActor* Actor)
		{
			UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter());
			if (!Blueprint)
			{
				return Actor->K2_GetComponentsByClass(UActorComponent::StaticClass());
			}
			TArray<FSubobjectDataHandle> Handles;
			GatherSubobjectHandles(Actor, Handles);
			TArray<UActorComponent*> Result;
			TSet<UActorComponent*> Seen;
			for (const FSubobjectDataHandle& Handle : Handles)
			{
				const FSubobjectData* Data = Handle.GetData();
				if (!Data || Data->IsActor())
				{
					continue;
				}
				UActorComponent* Obj = const_cast<UActorComponent*>(
					Cast<UActorComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data)));
				if (Obj && !Seen.Contains(Obj))
				{
					Seen.Add(Obj);
					Result.Add(Obj);
				}
			}
			return Result;
		}

		// Matches the trailing `_<digits>` on a reference to an actor-internal sub-object (e.g.
		// `<self>.MID_Foo_0`, `<actor>.SceneComponent_5`). Unreal appends `_N` to deduplicate names
		// when sub-objects are recreated (dynamic material instances, regenerated components, etc.),
		// so two semantically identical actors can produce differently-numbered references.
		FString StripAutoNameSuffix(const FString& Input)
		{
			static const FRegexPattern Pattern(TEXT("(<(?:self|actor)>[.:][A-Za-z_]\\w*)_\\d+(?=\\W|$)"));
			FRegexMatcher Matcher(Pattern, Input);
			FString Result;
			int32 LastEnd = 0;
			while (Matcher.FindNext())
			{
				const int32 MatchBegin = Matcher.GetMatchBeginning();
				const int32 MatchEnd = Matcher.GetMatchEnding();
				Result += Input.Mid(LastEnd, MatchBegin - LastEnd);
				Result += Matcher.GetCaptureGroup(1);
				LastEnd = MatchEnd;
			}
			Result += Input.Mid(LastEnd);
			return Result;
		}

		// Random GUIDs assigned per spawn - meaningful for engine bookkeeping but noise in a diff,
		// since two semantically identical actor instances will never share them.
		bool IsNondeterministicActorProperty(const FString& Name)
		{
			return Name == TEXT("actorGuid") || Name == TEXT("actorInstanceGuid");
		}
	}

	bool RequireEditable(UObject* Object)
	{
		AActor* Actor = Cast<AActor>(Object);
		if (!Actor)
		{
			if (const UActorComponent* Component = Cast<UActorComponent>(Object))
			{
				Actor = Cast<AActor>(Component->GetOuter());
			}
		}
		if (!Actor)
		{
			return true;
		}

		UWorld* World = Actor->GetWorld();
		if (!World)
		{
			return true;
		}

		ULevelInstanceSubsystem* LevelInstanceSubsystem = World->GetSubsystem<ULevelInstanceSubsystem>();
		if (!LevelInstanceSubsystem)
		{
			return true;
		}

		ILevelInstanceInterface* OwningLevelInstance = LevelInstanceSubsystem->GetOwningLevelInstance(Actor->GetLevel());
		if (!OwningLevelInstance || LevelInstanceSubsystem->IsEditingLevelInstance(OwningLevelInstance))
		{
			return true;
		}

		const AActor* LevelInstanceActor = CastChecked<AActor>(OwningLevelInstance);
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is inside level instance '%s' which is not in edit mode. Edit the level instance before modifying it."),
			*Actor->GetActorLabel(), *LevelInstanceActor->GetActorLabel()));
		return false;
	}

	void SetActorTransform(AActor* Actor, const FTransform& Xform, bool bWorldSpace)
	{
		if (!Actor)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
			return;
		}
		if (!RequireEditable(Actor))
		{
			return;
		}
		UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter());
		if (Blueprint)
		{
			USceneComponent* Root = ResolveRootComponent(Actor);
			if (!Root)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("Cannot set transform on blueprint actor \"%s\" because it has no root component. ")
					TEXT("Add a SceneComponent first."), *Actor->GetActorLabel()));
				return;
			}
			Root->Modify();
			Root->SetRelativeTransform(Xform, false, nullptr, ToTeleportType(true));
			RequireBlueprintCompiles(Blueprint);
			return;
		}
		if (USceneComponent* Root = Actor->GetRootComponent())
		{
			Root->Modify();
		}
		if (bWorldSpace)
		{
			Actor->SetActorTransform(Xform, false, nullptr, ToTeleportType(true));
		}
		else
		{
			Actor->SetActorRelativeTransform(Xform, false, nullptr, ToTeleportType(true));
		}
	}

	TSharedRef<FJsonObject> CanonicalActorStateJson(AActor* Actor)
	{
		const FString ActorPath = Actor->GetPathName();
		const FString ActorSelfPrefix = FString::Printf(TEXT("<self>:%s"), *Actor->GetName());

		UClass* ActorClass = Actor->GetClass();
		const bool bIsCdo = (Actor == ActorClass->GetDefaultObject());
		UBlueprint* Blueprint = bIsCdo ? UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter()) : nullptr;

		FString ClassPath;
		TOptional<FString> GenClassPath;
		TOptional<FString> GenClassSelfPrefix;
		if (Blueprint)
		{
			// BP-generated CDO: report the parent native class and normalize the per-Blueprint
			// generated class path so structurally identical BPs match.
			UClass* ParentClass = UBlueprintEditorLibrary::GetBlueprintParentClass(Blueprint);
			ClassPath = ParentClass ? ParentClass->GetPathName() : ActorClass->GetPathName();
			GenClassPath = ActorClass->GetPathName();
			GenClassSelfPrefix = FString::Printf(TEXT("<self>:%s"), *ActorClass->GetName());
		}
		else
		{
			ClassPath = ActorClass->GetPathName();
		}

		auto Normalize = [&ActorPath, &ActorSelfPrefix, &GenClassPath, &GenClassSelfPrefix](FString Value) -> FString
		{
			Value = Value.Replace(*ActorPath, TEXT("<actor>")).Replace(*ActorSelfPrefix, TEXT("<actor>:"));
			if (GenClassPath.IsSet())
			{
				Value = Value.Replace(**GenClassPath, TEXT("<class>")).Replace(**GenClassSelfPrefix, TEXT("<class>:"));
			}
			return StripAutoNameSuffix(Value);
		};

		// Editor-only components (e.g. billboard icons auto-added for empty actors or lights) are
		// visualization helpers, not saved state. Drop them so they don't show up as spurious diffs.
		TArray<UActorComponent*> AllComponents = EnumerateAllComponents(Actor);
		AllComponents.Sort([](const UActorComponent& A, const UActorComponent& B)
		{
			return A.GetName() < B.GetName();
		});

		const TSharedRef<FJsonObject> Components = MakeShared<FJsonObject>();
		for (UActorComponent* Comp : AllComponents)
		{
			if (!Comp || Comp->IsEditorOnly())
			{
				continue;
			}
			const TSharedRef<FJsonObject> Props = UE::ToolsetRegistry::CanonicalProperties(Comp);
			const TSharedRef<FJsonObject> NormalizedProps = MakeShared<FJsonObject>();
			for (const auto& Pair : Props->Values)
			{
				NormalizedProps->SetStringField(Pair.Key, Normalize(Pair.Value->AsString()));
			}
			const TSharedRef<FJsonObject> CompEntry = MakeShared<FJsonObject>();
			CompEntry->SetStringField(TEXT("class"), Comp->GetClass()->GetPathName());
			CompEntry->SetField(TEXT("properties"), MakeShared<FJsonValueObject>(NormalizedProps));
			Components->SetField(Comp->GetName(), MakeShared<FJsonValueObject>(CompEntry));
		}

		const TSharedRef<FJsonObject> ActorProps = UE::ToolsetRegistry::CanonicalProperties(Actor);
		const TSharedRef<FJsonObject> NormalizedActorProps = MakeShared<FJsonObject>();
		for (const auto& Pair : ActorProps->Values)
		{
			if (IsNondeterministicActorProperty(FString(Pair.Key.ToView())))
			{
				continue;
			}
			NormalizedActorProps->SetStringField(Pair.Key, Normalize(Pair.Value->AsString()));
		}

		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetStringField(TEXT("class"), ClassPath);
		Result->SetField(TEXT("properties"), MakeShared<FJsonValueObject>(NormalizedActorProps));
		Result->SetField(TEXT("components"), MakeShared<FJsonValueObject>(Components));
		return Result;
	}

	FString DiffActors(AActor* OldActor, AActor* NewActor)
	{
		if (!OldActor || !NewActor)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("OldActor and NewActor must not be null."));
			return FString();
		}
		return UE::ToolsetRegistry::DiffCanonicalJson(
			MakeShared<FJsonValueObject>(CanonicalActorStateJson(OldActor)),
			MakeShared<FJsonValueObject>(CanonicalActorStateJson(NewActor)));
	}

	UActorComponent* AddComponentSubobject(
		const FSubobjectDataHandle& BaseHandle, UClass* ComponentType, const FString& Name, UBlueprint* Blueprint)
	{
		USubobjectDataSubsystem* Subsystem = USubobjectDataSubsystem::Get();
		FAddNewSubobjectParams Params;
		Params.ParentHandle = BaseHandle;
		Params.NewClass = ComponentType;
		Params.BlueprintContext = Blueprint;
		FText FailReason;
		const FSubobjectDataHandle NewHandle = Subsystem->AddNewSubobject(Params, FailReason);
		if (!FailReason.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(FailReason.ToString());
			return nullptr;
		}
		Subsystem->RenameSubobject(NewHandle, FText::FromString(Name));

		// The caller (AddComponent) compiles the Blueprint once at the end of the call.
		FSubobjectData* NewData = NewHandle.GetData();
		return NewData ? const_cast<UActorComponent*>(
			Cast<UActorComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*NewData))) : nullptr;
	}

	UActorComponent* AddComponent(UObject* Owner, UClass* ComponentType, const FString& Name)
	{
		if (!Owner)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Owner must not be null."));
			return nullptr;
		}
		if (!ComponentType || !ComponentType->IsChildOf(UActorComponent::StaticClass()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s is not an ActorComponent."), ComponentType ? *ComponentType->GetName() : TEXT("null")));
			return nullptr;
		}
		if (!RequireEditable(Owner))
		{
			return nullptr;
		}

		// Extract the actor, blueprint, and component objects from the passed in owner, which could
		// be an Actor, Blueprint, or SceneComponent. If Blueprint is null it means we are dealing with
		// a scene instance.
		AActor* Actor = nullptr;
		UBlueprint* Blueprint = nullptr;
		USceneComponent* ParentComponent = nullptr;
		if (USceneComponent* OwnerComponent = Cast<USceneComponent>(Owner))
		{
			Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(OwnerComponent->GetOuter());
			// A blueprint component template's immediate outer is the generated class (or similar),
			// not an Actor - resolve the actor context from the Blueprint's CDO instead, matching
			// what USubobjectDataSubsystem::K2_GatherSubobjectDataForBlueprint does internally.
			Actor = Blueprint ? Cast<AActor>(GetDefaultObjectForBlueprint(Blueprint)) : Cast<AActor>(OwnerComponent->GetOuter());
			if (!Actor)
			{
				UKismetSystemLibrary::RaiseScriptError(
					FString::Printf(TEXT("%s is not an Actor instance."), *OwnerComponent->GetName()));
				return nullptr;
			}
			ParentComponent = OwnerComponent;
		}
		else if (AActor* OwnerActor = Cast<AActor>(Owner))
		{
			Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(OwnerActor->GetOuter());
			Actor = OwnerActor;
		}
		else if (UBlueprint* OwnerBlueprint = Cast<UBlueprint>(Owner))
		{
			Blueprint = OwnerBlueprint;
			Actor = Cast<AActor>(GetDefaultObjectForBlueprint(Blueprint));
			if (!Actor)
			{
				UKismetSystemLibrary::RaiseScriptError(
					FString::Printf(TEXT("%s is not an Actor Blueprint."), *Blueprint->GetName()));
				return nullptr;
			}
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("%s is not an Actor, Blueprint, or SceneComponent."), *Owner->GetName()));
			return nullptr;
		}

		// Get SubobjectDataHandles to the actor and the component we will attach to.
		FSubobjectDataHandle ActorHandle;
		FSubobjectDataHandle ParentHandle;
		TArray<FSubobjectDataHandle> Handles;
		GatherSubobjectHandles(Actor, Handles);
		for (const FSubobjectDataHandle& Handle : Handles)
		{
			FSubobjectData* Data = Handle.GetData();
			if (!Data)
			{
				continue;
			}
			if (ParentComponent && USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data) == ParentComponent)
			{
				ParentHandle = Handle;
			}
			else if (!ParentComponent && Data->IsRootComponent())
			{
				ParentHandle = Handle;
			}
			else if (Data->IsActor())
			{
				ActorHandle = Handle;
			}
			if (ParentHandle.IsValid() && ActorHandle.IsValid())
			{
				break;
			}
		}

		// Determine if we are attaching to an actor or a component.
		FSubobjectDataHandle BaseHandle;
		USubobjectDataSubsystem* Subsystem = USubobjectDataSubsystem::Get();
		if (ComponentType->IsChildOf(USceneComponent::StaticClass()))
		{
			// If adding a SceneComponent, we have to attach to a pre-existing SceneComponent, so we
			// add a root component if need be.
			if (!ParentHandle.IsValid())
			{
				FAddNewSubobjectParams RootParams;
				RootParams.ParentHandle = ActorHandle;
				RootParams.NewClass = USceneComponent::StaticClass();
				RootParams.BlueprintContext = Blueprint;
				FText FailReason;
				ParentHandle = Subsystem->AddNewSubobject(RootParams, FailReason);
				if (!FailReason.IsEmpty())
				{
					UKismetSystemLibrary::RaiseScriptError(FailReason.ToString());
					return nullptr;
				}
				Subsystem->RenameSubobject(ParentHandle, FText::FromString(TEXT("DefaultSceneRoot")));
			}
			BaseHandle = ParentHandle;
		}
		else
		{
			BaseHandle = ActorHandle;
		}

		// Now, create the new component sub-object, which will be attached either to the actor or a
		// component in the actor, and will either modify the scene instance or the blueprint.
		UActorComponent* NewComponent = AddComponentSubobject(BaseHandle, ComponentType, Name, Blueprint);
		if (!NewComponent)
		{
			return nullptr;
		}

		if (Blueprint)
		{
			RequireBlueprintCompiles(Blueprint);
		}
		return NewComponent;
	}

	UAsyncImportResult* ImportMeshFile(
		const FString& FolderPath, const FString& AssetName, const FString& SourceFile,
		bool bImportMaterials, bool bImportTextures, bool bReplaceExisting, bool bSave, UClass* MeshClass,
		TFunctionRef<void(UInterchangeGenericAssetsPipeline& Pipeline)> Configure)
	{
		using namespace UE::AsyncFunctionResult;

		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		UInterchangePipelineStackOverride* PipelineOverride = nullptr;
		bool bCheckDestination = true;
		ExceptionHandler.CaptureErrorsIn([&SourceFile, bImportMaterials, bImportTextures, &Configure, &PipelineOverride, &bCheckDestination]()
		{
			if (!UE::ToolsetRegistry::RequireInterchangeSupports(SourceFile, EInterchangeTranslatorAssetType::Meshes, TEXT("meshes")))
			{
				return;
			}

			// Copies of the project's pipelines, so adjusting them leaves the project's own untouched.
			const TArray<UInterchangePipelineBase*> Pipelines = UInterchangeProjectSettingsScript::GetPipelineStackFromSourceData(
				/*bIsSceneImport=*/false, UInterchangeManager::CreateSourceData(SourceFile));
			UInterchangeGenericAssetsPipeline* AssetsPipeline = nullptr;
			for (UInterchangePipelineBase* Pipeline : Pipelines)
			{
				AssetsPipeline = Cast<UInterchangeGenericAssetsPipeline>(Pipeline);
				if (AssetsPipeline)
				{
					break;
				}
			}
			if (!AssetsPipeline)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("The project's Interchange pipeline stack for \"%s\" has no generic assets pipeline to apply the import options to."),
					*SourceFile));
				return;
			}

			if (UInterchangeGenericMaterialPipeline* MaterialPipeline = AssetsPipeline->MaterialPipeline)
			{
				MaterialPipeline->bImportMaterials = bImportMaterials;
				if (MaterialPipeline->TexturePipeline)
				{
					MaterialPipeline->TexturePipeline->bImportTextures = bImportMaterials && bImportTextures;
				}
			}
			Configure(*AssetsPipeline);

			PipelineOverride = NewObject<UInterchangePipelineStackOverride>();
			for (UInterchangePipelineBase* Pipeline : Pipelines)
			{
				PipelineOverride->AddPipeline(Pipeline);
			}
			bCheckDestination = !AssetsPipeline->bSceneNameSubFolder && !AssetsPipeline->bAssetTypeSubFolders;
		});
		if (!PipelineOverride)
		{
			return MakeErrorResult<UAsyncImportResult>(ExceptionHandler.GetException());
		}

		return UE::ToolsetRegistry::ImportAsset(FolderPath, AssetName, SourceFile, /*Factory=*/nullptr, PipelineOverride,
			bReplaceExisting, bSave, MeshClass, bCheckDestination);
	}
}
