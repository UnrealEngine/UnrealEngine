// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneShared.h"
#include "Algo/AllOf.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Debug/DebugDrawComponent.h"
#include "Engine/Brush.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Light.h"
#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Info.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/PlayerState.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Misc/DefaultValueHelper.h"
#include "PlayCheckSceneSnapshot.h"
#include "UObject/Package.h"
#include "VT/RuntimeVirtualTexture.h"
#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#endif

namespace UE::PlayCheckScene::Private
{
FString PackageNameWithoutPIEPrefix(const UObject& Object)
{
	return UWorld::RemovePIEPrefix(Object.GetOutermost()->GetName());
}

FString ClassDisplayName(const UClass& Class)
{
	FString Name = Class.GetName();
	if (!Class.HasAnyClassFlags(CLASS_Native))
	{
		Name.RemoveFromEnd(TEXT("_C"));
	}
	return Name;
}

FString ObjectIdIfDifferent(const AActor& Actor, const FString& Label)
{
	return Actor.GetName() != Label ? Actor.GetName() : FString();
}

const UClass* FirstNativeClass(const UClass* Class)
{
	while (Class != nullptr && !Class->HasAnyClassFlags(CLASS_Native))
	{
		Class = Class->GetSuperClass();
	}
	return Class;
}

FPlayCheckSceneWorldInfo MakeWorldInfo(const UWorld& World)
{
	FPlayCheckSceneWorldInfo Info;
	Info.Name = World.GetName();
	Info.Map = PackageNameWithoutPIEPrefix(World);
	Info.Type = World.WorldType;
	Info.NetMode = ToString(World.GetNetMode());
	const FWorldContext* const Context = GEngine != nullptr ? GEngine->GetWorldContextFromWorld(&World) : nullptr;
	Info.bHasLocalPlayer = Context != nullptr && Context->OwningGameInstance != nullptr && Context->OwningGameInstance->GetFirstLocalPlayerController(&World) != nullptr;
	if (Context != nullptr && Context->WorldType == EWorldType::PIE)
	{
		Info.PIEInstance = Context->PIEInstance;
	}
	const bool bPlay = World.WorldType == EWorldType::PIE || World.WorldType == EWorldType::Game;
	const ENetMode NetMode = World.GetNetMode();
	if (World.WorldType == EWorldType::Editor)
	{
		Info.Spec = TEXT("editor");
	}
	else if (bPlay && (NetMode == NM_DedicatedServer || NetMode == NM_ListenServer))
	{
		Info.Spec = TEXT("server");
	}
	else if (Info.PIEInstance.IsSet())
	{
		Info.Spec = FString::Printf(TEXT("pie:%d"), Info.PIEInstance.GetValue());
	}
	else
	{
		Info.Spec = World.GetName();
	}
	return Info;
}

FNamePattern::FNamePattern(const FString& Pattern)
{
	if (Pattern.Len() > 2 && Pattern.StartsWith(TEXT("/")) && Pattern.EndsWith(TEXT("/")))
	{
		Regex.Emplace(Pattern.Mid(1, Pattern.Len() - 2));
	}
	else
	{
		Substring = Pattern;
	}
}

bool FNamePattern::Matches(const FString& Name) const
{
	if (Regex.IsSet())
	{
		FRegexMatcher Matcher(Regex.GetValue(), Name);
		return Matcher.FindNext();
	}
	return Substring.IsEmpty() || Name.Contains(Substring, ESearchCase::IgnoreCase);
}

FActorFilter::FActorFilter(const TArray<TSubclassOf<AActor>>& InClasses, const TArray<FName>& InTags, const FString& NamePattern, const bool bInIncludeEnvironment)
	: Name(NamePattern)
	, bIncludeEnvironment(bInIncludeEnvironment)
{
	for (const TSubclassOf<AActor>& Class : InClasses)
	{
		if (Class != nullptr)
		{
			Classes.Add(Class.Get());
		}
	}
	for (const FName Tag : InTags)
	{
		if (!Tag.IsNone())
		{
			Tags.Add(Tag);
		}
	}
}

bool FActorFilter::Matches(const AActor& Actor, const EPlayCheckSceneKind Kind, bool& bOutSkippedAsEnvironment) const
{
	bOutSkippedAsEnvironment = false;
	if (!bIncludeEnvironment && IsEnvironmentKind(Kind))
	{
		bOutSkippedAsEnvironment = true;
		return false;
	}
	if (!Classes.IsEmpty() && !Classes.ContainsByPredicate([&Actor](const UClass* Class) { return Actor.IsA(Class); }))
	{
		return false;
	}
	// FName comparison ignores case.
	if (!Tags.IsEmpty() && !Tags.ContainsByPredicate([&Actor](const FName Tag) { return Actor.Tags.Contains(Tag); }))
	{
		return false;
	}
	return Name.IsEmpty() || Name.Matches(Actor.GetActorNameOrLabel()) || Name.Matches(Actor.GetName());
}

FPropertyReader::FPropertyReader(const TArray<FString>& InPaths)
{
	for (const FString& Path : InPaths)
	{
		const FString Trimmed = Path.TrimStartAndEnd();
		if (!Trimmed.IsEmpty() && !Paths.Contains(Trimmed))
		{
			Paths.Add(Trimmed);
		}
	}
	for (const FString& Path : Paths)
	{
		// Name, Name.Name, Name[3].Name: a step that does not parse leaves the path empty, so it never resolves.
		TArray<FSegment>& Steps = Segments.AddDefaulted_GetRef();
		TArray<FString> Parts;
		Path.ParseIntoArray(Parts, TEXT("."), /*InCullEmpty=*/false);
		for (const FString& Part : Parts)
		{
			FSegment& Step = Steps.AddDefaulted_GetRef();
			int32 Open = INDEX_NONE;
			if (!Part.FindChar(TEXT('['), Open))
			{
				Step.Name = FName(*Part);
			}
			else
			{
				const FString IndexText = Part.Mid(Open + 1, Part.Len() - Open - 2);
				// Digits only, and no more than an int32 holds: Atoi would wrap a longer one to a negative index.
				const bool bDigits = !IndexText.IsEmpty() && IndexText.Len() <= 10 && Algo::AllOf(IndexText, [](const TCHAR Char) { return FChar::IsDigit(Char); });
				if (!Part.EndsWith(TEXT("]")) || !bDigits || FCString::Atoi64(*IndexText) > MAX_int32)
				{
					Steps.Reset();
					break;
				}
				Step.Name = FName(*Part.Left(Open));
				Step.ArrayIndex = static_cast<int32>(FCString::Atoi64(*IndexText));
			}
			if (Step.Name.IsNone())
			{
				Steps.Reset();
				break;
			}
		}
	}
	Found.Init(false, Paths.Num());
}

namespace
{
	// The property's own text form; text properties read as their display string rather than NSLOCTEXT(...).
	// ExportTextItem, not ExportText_Direct: with no delta, ExportText_Direct writes nothing for a value equal to the
	// type's zero, so 0, false and an empty object would all read as "".
	FString PropertyValueText(const FProperty& Property, const void* const Value)
	{
		if (const FTextProperty* const Text = CastField<FTextProperty>(&Property))
		{
			return Text->GetPropertyValue(Value).ToString();
		}
		FString Exported;
		Property.ExportTextItem_Direct(Exported, Value, nullptr, nullptr, PPF_None);
		return Exported;
	}
}

const FProperty* FPropertyReader::FindProperty(const UStruct& Struct, const FName Name)
{
	const TPair<FObjectKey, FName> Key(FObjectKey(&Struct), Name);
	if (const FProperty* const* const Cached = Properties.Find(Key))
	{
		return *Cached;
	}
	return Properties.Add(Key, FindFProperty<FProperty>(&Struct, Name));
}

namespace
{
	FString MaterialPathText(const UMaterialInterface* const Material)
	{
		return Material != nullptr ? Material->GetPathName() : FString(TEXT("None"));
	}

	// A material parameter's value as the material renders it: the instance's own override, else its parents', else
	// the material's default. Scalars read as numbers, colours as (R=,G=,B=,A=), double vectors as (X=,Y=,Z=,W=), textures
	// and runtime virtual textures as their path. Only the material's own (global) parameters: not a layer's or blend's.
	TOptional<FString> MaterialParameterText(const UMaterialInterface& Material, const FName Name)
	{
		const FHashedMaterialParameterInfo Info(Name);
		float Scalar = 0.0f;
		if (Material.GetScalarParameterValue(Info, Scalar))
		{
			return FString::SanitizeFloat(Scalar);
		}
		// Double vectors before colours: Niagara writes a world position as both under one name, and the double one is
		// the precise one.
		FVector4d DoubleVector;
		if (Material.GetDoubleVectorParameterValue(Info, DoubleVector))
		{
			return FString::Printf(TEXT("(X=%f,Y=%f,Z=%f,W=%f)"), DoubleVector.X, DoubleVector.Y, DoubleVector.Z, DoubleVector.W);
		}
		FLinearColor Color;
		if (Material.GetVectorParameterValue(Info, Color))
		{
			return Color.ToString();
		}
		UTexture* Texture = nullptr;
		if (Material.GetTextureParameterValue(Info, Texture))
		{
			return Texture != nullptr ? Texture->GetPathName() : FString(TEXT("None"));
		}
		URuntimeVirtualTexture* VirtualTexture = nullptr;
		if (Material.GetPartial<FMaterialInterfaceEngineData>().GetRuntimeVirtualTextureParameterValue(Info, VirtualTexture))
		{
			return VirtualTexture != nullptr ? VirtualTexture->GetPathName() : FString(TEXT("None"));
		}
		return {};
	}

	// How many material slots Primitive has. A material billboard keeps its materials in Elements and reports none.
	int32 MaterialSlotCount(const UPrimitiveComponent& Primitive)
	{
		if (const UMaterialBillboardComponent* const Billboard = Cast<UMaterialBillboardComponent>(&Primitive))
		{
			return Billboard->Elements.Num();
		}
		return Primitive.GetNumMaterials();
	}
}

TOptional<FString> FPropertyReader::Read(const AActor& Actor, const int32 Index)
{
	const TArray<FSegment>& Steps = Segments[Index];
	// Walk object and struct properties, and array elements, to the last step. Two steps are not properties: Materials[N]
	// on a primitive component is the material its slot N renders with, and a name on a material is one of its parameters.
	const void* Container = &Actor;
	const UStruct* Struct = Actor.GetClass();
	const UObject* Object = &Actor;
	for (int32 Step = 0; Step < Steps.Num(); ++Step)
	{
		const bool bLast = Step == Steps.Num() - 1;
		// On a material, a parameter wins over a property of the same name: UMaterial's own Roughness or Metallic input
		// would otherwise hide the parameter the material renders with.
		if (const UMaterialInterface* const Material = Cast<UMaterialInterface>(Object); Material != nullptr && bLast && Steps[Step].ArrayIndex == INDEX_NONE)
		{
			if (TOptional<FString> Parameter = MaterialParameterText(*Material, Steps[Step].Name))
			{
				Found[Index] = true;
				return Parameter;
			}
		}
		const FProperty* Property = FindProperty(*Struct, Steps[Step].Name);
		if (Property == nullptr)
		{
			const UPrimitiveComponent* const Primitive = Cast<UPrimitiveComponent>(Object);
			if (Primitive != nullptr && Steps[Step].Name == TEXT("Materials") && Steps[Step].ArrayIndex != INDEX_NONE)
			{
				if (Steps[Step].ArrayIndex < 0 || Steps[Step].ArrayIndex >= MaterialSlotCount(*Primitive))
				{
					return {};
				}
				const UMaterialInterface* const Material = Primitive->GetMaterial(Steps[Step].ArrayIndex);
				if (bLast)
				{
					Found[Index] = true;
					return MaterialPathText(Material);
				}
				if (Material == nullptr)
				{
					return {};
				}
				Container = Material;
				Struct = Material->GetClass();
				Object = Material;
				continue;
			}
			return {};
		}
		const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
		if (const int32 ArrayIndex = Steps[Step].ArrayIndex; ArrayIndex != INDEX_NONE)
		{
			if (const FArrayProperty* const Array = CastField<FArrayProperty>(Property))
			{
				FScriptArrayHelper Elements(Array, Value);
				if (!Elements.IsValidIndex(ArrayIndex))
				{
					return {};
				}
				Value = Elements.GetRawPtr(ArrayIndex);
				Property = Array->Inner;
			}
			else if (ArrayIndex >= 0 && ArrayIndex < Property->ArrayDim)
			{
				// A fixed-size C++ array: elements sit one after another.
				Value = Property->ContainerPtrToValuePtr<void>(Container, ArrayIndex);
			}
			else
			{
				return {};
			}
		}
		if (bLast)
		{
			Found[Index] = true;
			return PropertyValueText(*Property, Value);
		}
		if (const FObjectPropertyBase* const ObjectProperty = CastField<FObjectPropertyBase>(Property))
		{
			const UObject* const Next = ObjectProperty->GetObjectPropertyValue(Value);
			if (Next == nullptr)
			{
				return {};
			}
			Container = Next;
			Struct = Next->GetClass();
			Object = Next;
		}
		else if (const FStructProperty* const StructProperty = CastField<FStructProperty>(Property))
		{
			Container = Value;
			Struct = StructProperty->Struct;
			Object = nullptr;
		}
		else
		{
			return {};
		}
	}
	return {};
}

TArray<FString> FPropertyReader::NotFound() const
{
	TArray<FString> Missing;
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		if (!Found[Index])
		{
			Missing.Add(Paths[Index]);
		}
	}
	return Missing;
}

bool IsGameplayPrimitive(const UPrimitiveComponent& Primitive)
{
	return Primitive.IsRegistered() && !Primitive.IsEditorOnly() && !Primitive.IsA<UDebugDrawComponent>()
		&& (Primitive.IsVisible() || Primitive.IsCollisionEnabled());
}

FBox GameplayBounds(const AActor& Actor)
{
	FBox Bounds(ForceInit);
	TInlineComponentArray<UPrimitiveComponent*> Primitives;
	Actor.GetComponents(Primitives, /*bIncludeFromChildActors=*/true);
	for (const UPrimitiveComponent* const Primitive : Primitives)
	{
		if (IsGameplayPrimitive(*Primitive))
		{
			Bounds += Primitive->Bounds.GetBox();
		}
	}
	return Bounds;
}

bool IsPlayerPawn(const APawn& Pawn)
{
	// A remote player's pawn has no controller on a client, but it does have a player state.
	const APlayerState* const PlayerState = Pawn.GetPlayerState();
	return Pawn.IsPlayerControlled() || (PlayerState != nullptr && !PlayerState->IsABot());
}

EPlayCheckSceneKind ClassifyKind(const AActor& Actor)
{
	if (const APawn* const Pawn = Cast<APawn>(&Actor))
	{
		return IsPlayerPawn(*Pawn) ? EPlayCheckSceneKind::Player : EPlayCheckSceneKind::Pawn;
	}
	if (Actor.IsA<ACameraActor>())
	{
		return EPlayCheckSceneKind::Camera;
	}
	if (Actor.IsA<APlayerStart>())
	{
		return EPlayCheckSceneKind::PlayerStart;
	}
	if (Actor.IsA<ALight>() || Actor.IsA<ASkyLight>())
	{
		return EPlayCheckSceneKind::Light;
	}
	if (Actor.IsA<ABrush>())
	{
		return EPlayCheckSceneKind::Volume;
	}
	if (Actor.IsA<AInfo>() || Actor.IsA<AController>() || Actor.IsA<APlayerCameraManager>() || Actor.IsA<AHUD>())
	{
		return EPlayCheckSceneKind::System;
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives;
	Actor.GetComponents(Primitives);
	if (!Primitives.ContainsByPredicate([](const UPrimitiveComponent* Primitive) { return IsGameplayPrimitive(*Primitive); }))
	{
		return EPlayCheckSceneKind::Environment;
	}
	return Actor.IsA<AStaticMeshActor>() ? EPlayCheckSceneKind::StaticMesh : EPlayCheckSceneKind::Actor;
}

bool IsEnvironmentKind(const EPlayCheckSceneKind Kind)
{
	return Kind == EPlayCheckSceneKind::Light || Kind == EPlayCheckSceneKind::Volume || Kind == EPlayCheckSceneKind::System || Kind == EPlayCheckSceneKind::Environment;
}

FString KindName(const EPlayCheckSceneKind Kind)
{
	return StaticEnum<EPlayCheckSceneKind>()->GetNameStringByValue(static_cast<int64>(Kind));
}

FString DirectionName(const EPlayCheckSceneDirection Direction)
{
	return StaticEnum<EPlayCheckSceneDirection>()->GetNameStringByValue(static_cast<int64>(Direction));
}

double BearingDegrees(const FVector& Delta, const double FacingYaw)
{
	return FRotator::NormalizeAxis(FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X)) - FacingYaw);
}

EPlayCheckSceneDirection ToDirection(const double Bearing)
{
	const double Magnitude = FMath::Abs(Bearing);
	const bool bRight = Bearing > 0.0;
	if (Magnitude <= 22.5) { return EPlayCheckSceneDirection::Ahead; }
	if (Magnitude <= 67.5) { return bRight ? EPlayCheckSceneDirection::AheadRight : EPlayCheckSceneDirection::AheadLeft; }
	if (Magnitude <= 112.5) { return bRight ? EPlayCheckSceneDirection::Right : EPlayCheckSceneDirection::Left; }
	if (Magnitude <= 157.5) { return bRight ? EPlayCheckSceneDirection::BehindRight : EPlayCheckSceneDirection::BehindLeft; }
	return EPlayCheckSceneDirection::Behind;
}

const TCHAR* DistanceBand(const double Distance)
{
	if (Distance < 500.0) { return TEXT("0-5m"); }
	if (Distance < 2000.0) { return TEXT("5-20m"); }
	if (Distance < 5000.0) { return TEXT("20-50m"); }
	return TEXT("50m+");
}

FString NetGuidString(const UWorld& World, const AActor& Actor)
{
	const UNetDriver* const Driver = World.GetNetDriver();
	if (Driver == nullptr)
	{
		return FString();
	}
	if (Driver->IsUsingIrisReplication())
	{
#if UE_WITH_IRIS
		// The server assigns the handle and sends it to every client; its id leaves out which replication system holds it.
		if (const UEngineReplicationBridge* const Bridge = UE::Net::FReplicationSystemUtil::GetEngineReplicationBridge(&World))
		{
			const UE::Net::FNetRefHandle Handle = Bridge->GetReplicatedRefHandle(&Actor);
			if (Handle.IsValid())
			{
				return FString::Printf(TEXT("iris:%llu"), Handle.GetId());
			}
		}
#endif
		return FString();
	}
	if (!Driver->GuidCache.IsValid())
	{
		return FString();
	}
	const FNetworkGUID Guid = Driver->GuidCache->GetNetGUID(&Actor);
	return Guid.IsValid() ? Guid.ToString() : FString();
}

const APlayerController* FindPlayerController(UWorld& World, const int32 OneBasedIndex)
{
	if (OneBasedIndex <= 0)
	{
		if (const APlayerController* const Viewing = FindViewingPlayerController(World))
		{
			return Viewing;
		}
		if (World.GetNetMode() != NM_DedicatedServer)
		{
			return nullptr;
		}
	}
	int32 Index = 1;
	for (FConstPlayerControllerIterator It = World.GetPlayerControllerIterator(); It; ++It, ++Index)
	{
		if (OneBasedIndex <= 0 || Index == OneBasedIndex)
		{
			return It->Get();
		}
	}
	return nullptr;
}

TValueOrError<const AActor*, FString> FindActorByName(UWorld& World, const FString& Name)
{
	TArray<const AActor*> Partial;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor* const Actor = *It;
		if (Actor->IsEditorOnly())
		{
			continue;
		}
		const FString Label = Actor->GetActorNameOrLabel();
		if (Label.Equals(Name, ESearchCase::IgnoreCase) || Actor->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return MakeValue(Actor);
		}
		if (Label.Contains(Name) || Actor->GetName().Contains(Name))
		{
			Partial.Add(Actor);
		}
	}
	if (Partial.Num() == 1)
	{
		return MakeValue(Partial[0]);
	}
	if (Partial.IsEmpty())
	{
		return MakeError(FString::Printf(TEXT("No actor in world '%s' is named or labelled '%s'. Subject takes player, player:N, camera, point:X,Y,Z[,Yaw], none, or an actor's label or name."), *World.GetName(), *Name));
	}
	TArray<FString> Names;
	for (int32 Index = 0; Index < FMath::Min(Partial.Num(), 8); ++Index)
	{
		Names.Add(Partial[Index]->GetActorNameOrLabel());
	}
	return MakeError(FString::Printf(TEXT("'%s' matches %d actors (%s%s); name one exactly."), *Name, Partial.Num(), *FString::Join(Names, TEXT(", ")), Partial.Num() > Names.Num() ? TEXT(", ...") : TEXT("")));
}

TValueOrError<FSubject, FString> ResolveSubject(UWorld& World, const FString& RawSpec, const bool bBearingFromView)
{
	FSubject Subject;
	const FString Spec = RawSpec.TrimStartAndEnd();
	if (Spec.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		return MakeValue(Subject);
	}

	// "PlayerStart_2" and the like are actor names, not the player.
	const bool bCamera = Spec.Equals(TEXT("camera"), ESearchCase::IgnoreCase);
	const bool bPlayer = Spec.IsEmpty() || Spec.Equals(TEXT("player"), ESearchCase::IgnoreCase) || Spec.StartsWith(TEXT("player:"), ESearchCase::IgnoreCase);
	if (bPlayer || bCamera)
	{
		int32 OneBasedIndex = 0;
		FString IndexText;
		if (bPlayer && Spec.Split(TEXT(":"), nullptr, &IndexText) && (!FDefaultValueHelper::ParseInt(IndexText, OneBasedIndex) || OneBasedIndex <= 0))
		{
			return MakeError(FString::Printf(TEXT("Subject '%s': the player number must be a whole number from 1, e.g. player:2."), *Spec));
		}
		const APlayerController* const PlayerController = FindPlayerController(World, OneBasedIndex);
		if (PlayerController == nullptr)
		{
			return MakeError(FString::Printf(TEXT("World '%s' (%s) has no %s player controller. In the editor world use an actor name or point:X,Y,Z."),
				*World.GetName(), *ToString(World.GetNetMode()), OneBasedIndex > 0 ? *FString::Printf(TEXT("#%d"), OneBasedIndex) : TEXT("viewing")));
		}
		Subject.bResolved = true;
		Subject.PlayerController = PlayerController;
		const APawn* const Pawn = PlayerController->GetPawn();
		if (bCamera || Pawn == nullptr)
		{
			FVector ViewLocation;
			FRotator ViewRotation;
			PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
			Subject.Kind = EPlayCheckSceneSubjectKind::Camera;
			Subject.Location = ViewLocation;
			Subject.FacingYaw = ViewRotation.Yaw;
			Subject.bFacingFromView = true;
			if (!bCamera)
			{
				Subject.Note = TEXT("The player controller has no pawn, so the subject is its view point.");
			}
			return MakeValue(Subject);
		}
		Subject.Actor = Pawn;
		Subject.Kind = EPlayCheckSceneSubjectKind::Player;
		Subject.Location = Pawn->GetActorLocation();
		Subject.FacingYaw = bBearingFromView ? PlayerController->GetControlRotation().Yaw : Pawn->GetActorRotation().Yaw;
		Subject.bFacingFromView = bBearingFromView;
		return MakeValue(Subject);
	}

	if (Spec.StartsWith(TEXT("point:"), ESearchCase::IgnoreCase))
	{
		const FString Point = Spec.RightChop(6);
		FVector Location;
		FVector4 LocationAndYaw;
		if (FDefaultValueHelper::ParseVector(Point, Location))
		{
			Subject.Location = Location;
		}
		else if (FDefaultValueHelper::ParseVector4(Point, LocationAndYaw))
		{
			Subject.Location = FVector(LocationAndYaw);
			Subject.FacingYaw = LocationAndYaw.W;
		}
		else
		{
			return MakeError(FString::Printf(TEXT("Subject '%s' must be point:X,Y,Z or point:X,Y,Z,Yaw in centimetres and degrees."), *Spec));
		}
		Subject.bResolved = true;
		Subject.Kind = EPlayCheckSceneSubjectKind::Point;
		return MakeValue(Subject);
	}

	TValueOrError<const AActor*, FString> Found = FindActorByName(World, Spec);
	if (Found.HasError())
	{
		return MakeError(Found.StealError());
	}
	Subject.bResolved = true;
	Subject.Actor = Found.GetValue();
	Subject.Kind = EPlayCheckSceneSubjectKind::Actor;
	Subject.Location = Subject.Actor->GetActorLocation();
	Subject.FacingYaw = Subject.Actor->GetActorRotation().Yaw;
	if (const APawn* const Pawn = Cast<APawn>(Subject.Actor))
	{
		Subject.PlayerController = Cast<APlayerController>(Pawn->GetController());
		if (bBearingFromView && Pawn->GetController() != nullptr)
		{
			Subject.FacingYaw = Pawn->GetController()->GetControlRotation().Yaw;
			Subject.bFacingFromView = true;
		}
	}
	return MakeValue(Subject);
}
}
