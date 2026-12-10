// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diagnostics/ControllerComponentDebugDraw.h"
#include "Components/LineBatchComponent.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(ControllerComponentDebugDraw)

#if WITH_EDITOR
bool UControllerComponentDebugDraw::bIsDebugDrawActive = true;
#else
bool UControllerComponentDebugDraw::bIsDebugDrawActive = false;
#endif

UControllerComponentDebugDraw* UControllerComponentDebugDraw::GetDebugDraw(const APlayerController& PC)
{
	return PC.FindComponentByClass<UControllerComponentDebugDraw>();
}

bool UControllerComponentDebugDraw::CanInitializeDebugDraw(const APlayerController& PC)
{
	return bIsDebugDrawActive;
}

UControllerComponentDebugDraw* UControllerComponentDebugDraw::InitializeDebugDraw(APlayerController& PC, const FSoftClassPath& SoftClassPath)
{
	UControllerComponentDebugDraw* ControllerComponentDebugDraw = GetDebugDraw(PC);
	if (!ControllerComponentDebugDraw && PC.HasAuthority())
	{
		// Create the Controller Component on the server only, it gets replicated to client
		const UClass* DebugDrawClass = SoftClassPath.TryLoadClass<UControllerComponentDebugDraw>();
		if (!DebugDrawClass)
		{
			DebugDrawClass = StaticClass();
		}
		ControllerComponentDebugDraw = NewObject<UControllerComponentDebugDraw>(&PC, DebugDrawClass, TEXT("ControllerComponentDebugDraw"));
		ControllerComponentDebugDraw->RegisterComponent();
	}
	return ControllerComponentDebugDraw;
}

UControllerComponentDebugDraw::UControllerComponentDebugDraw(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	SetIsReplicatedByDefault(true);
}

void UControllerComponentDebugDraw::SetDebugDrawEnabled_Implementation(bool bEnabled, const uint32 ChannelID)
{
	if (ChannelID != 0)
	{
		EnabledChannels.Add(ChannelID, bEnabled);
		if (!HasAuthority())
		{
			for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
			{
				if (PersistentLineBatcher.ChannelID == ChannelID)
				{
					PersistentLineBatcher.PersistentLineBatcher->SetHiddenInGame(!bEnabled);
					return;
				}
			}
		}
	}
	else
	{
		bIsDebugDrawEnabled = bEnabled;
		if (!HasAuthority())
		{
			for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
			{
				PersistentLineBatcher.PersistentLineBatcher->SetHiddenInGame(!IsChannelEnabled(PersistentLineBatcher.ChannelID));
			}
		}
	}
}

void UControllerComponentDebugDraw::ClearChannel_Implementation(const uint32 ChannelID)
{
	for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
	{
		if (PersistentLineBatcher.ChannelID == ChannelID)
		{
			PersistentLineBatcher.PersistentLineBatcher->Flush();
			break;
		}
	}

	for (int32 Idx = DebugDrawTexts.Num() - 1; Idx >= 0; --Idx)
	{
		if (DebugDrawTexts[Idx].ChannelID == ChannelID)
		{
			DebugDrawTexts.RemoveAtSwap(Idx);
		}
	}
}

void UControllerComponentDebugDraw::Clear_Implementation(const uint32 ChannelID, const uint32 InstanceID)
{
	for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
	{
		if (PersistentLineBatcher.ChannelID == ChannelID)
		{
			PersistentLineBatcher.PersistentLineBatcher->ClearBatch(InstanceID);
			break;
		}
	}

	for (int32 Idx = DebugDrawTexts.Num() - 1; Idx >= 0; --Idx)
	{
		if (DebugDrawTexts[Idx].ChannelID == ChannelID && DebugDrawTexts[Idx].InstanceID == InstanceID)
		{
			DebugDrawTexts.RemoveAtSwap(Idx);
		}
	}
}


void UControllerComponentDebugDraw::Reset_Implementation(const uint32 ChannelID)
{
	for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
	{
		if (PersistentLineBatcher.ChannelID == ChannelID)
		{
			PersistentLineBatcher.PersistentLineBatcher->Flush();
			PersistentLineBatcher.PersistentLineBatcher->SetHiddenInGame(false);
			break;
		}
	}

	for (int32 Idx = DebugDrawTexts.Num() - 1; Idx >= 0; --Idx)
	{
		if (DebugDrawTexts[Idx].ChannelID == ChannelID)
		{
			DebugDrawTexts.RemoveAtSwap(Idx);
		}
	}
}

ULineBatchComponent* UControllerComponentDebugDraw::GetDebugLineBatcher(const uint32 ChannelID, bool bPersistentLines, const float LifeTime)
{
	if (UWorld* World = GetWorld())
	{
		if (!bPersistentLines && LifeTime < UE_KINDA_SMALL_NUMBER )
		{
			return World->GetLineBatcher(UWorld::ELineBatcherType::World);
		}

		for (const FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
		{
			if (PersistentLineBatcher.ChannelID == ChannelID)
			{
				return PersistentLineBatcher.PersistentLineBatcher.Get();
			}
		}

		FPersistentLineBatcher& PersistentLineBatcher = PersistentLineBatchers.Emplace_GetRef();
		PersistentLineBatcher.ChannelID = ChannelID;
		PersistentLineBatcher.PersistentLineBatcher = NewObject<ULineBatchComponent>();
		PersistentLineBatcher.PersistentLineBatcher->bCalculateAccurateBounds = false;
		PersistentLineBatcher.PersistentLineBatcher->RegisterComponentWithWorld(World);
		PersistentLineBatcher.PersistentLineBatcher->SetHiddenInGame(!IsChannelEnabled(ChannelID));
		
		return PersistentLineBatcher.PersistentLineBatcher.Get();
	}
	return nullptr;
}

void UControllerComponentDebugDraw::OnUnregister()
{
	for (FPersistentLineBatcher& PersistentLineBatcher : PersistentLineBatchers)
	{
		PersistentLineBatcher.PersistentLineBatcher->UnregisterComponent();
	}

	Super::OnUnregister();
}

void UControllerComponentDebugDraw::TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction)
{
	if (APlayerController* PlayerController = GetController<APlayerController>())
	{
		if (PlayerController->MyHUD)
		{
			for (int32 Idx = DebugDrawTexts.Num() - 1; Idx >= 0; --Idx)
			{
				FDebugDrawText& DebugDrawText = DebugDrawTexts[Idx];

				if (IsChannelEnabled(DebugDrawText.ChannelID))
				{
					PlayerController->MyHUD->AddDebugText(
						DebugDrawText.DebugText,
						PlayerController,
						/*Duration=*/ 0.f,
						DebugDrawText.DebugTextPosition,
						/*DesiredOffset=*/ {},
						DebugDrawText.TextColor,
						/*bSkipOverwriteCheck=*/ true,
						/*bAbsoluteLocation=*/ true,
						/*bKeepAttachedToActor=*/ false,
						nullptr,
						DebugDrawText.FontScale,
						DebugDrawText.bDrawShadow);
				}

				if (DebugDrawTexts[Idx].TimeRemaining > 0.f)
				{
					DebugDrawTexts[Idx].TimeRemaining -= DeltaTime;
					if (DebugDrawTexts[Idx].TimeRemaining <= 0.f)
					{
						DebugDrawTexts.RemoveAtSwap(Idx);
					}
				}				
			}
		}
	}

	if (DebugDrawTexts.IsEmpty())
	{
		SetComponentTickEnabled(false);
	}
}

bool UControllerComponentDebugDraw::IsChannelEnabled(const uint32 ChannelID) const
{
	if (const bool* bIsChannelEnabled = EnabledChannels.Find(ChannelID))
	{
		return *bIsChannelEnabled;
	}
	return bIsDebugDrawEnabled;
}


float UControllerComponentDebugDraw::GetDebugLifeTime(const float LifeTime, const bool bPersistent) const
{
	if (bPersistent)
	{
		return -1.f;
	}
	if (LifeTime > 0.f)
	{
		return LifeTime;
	}

	const UWorld* World = GetWorld();
	if (UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr)
	{
		return 1.f / NetDriver->GetNetServerMaxTickRate();
	}
	return 0.f;
	
}

void UControllerComponentDebugDraw::DrawDebugSphere(FVector const& Center, const float Radius, int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugSphereInternal(Center, Radius, Segments, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugSphereInternal_Implementation(FVector const& Center, const float Radius, int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float SphereLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);

		LineBatcher->DrawSphere(Center, Radius, Segments, Color, SphereLifeTime, SDPG_World, Thickness, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugCylinder(FVector const& Start, FVector const& End, const float Radius, int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID) 
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugCylinderInternal(Start, End, Radius, Segments, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugCylinderInternal_Implementation(FVector const& Start, FVector const& End, const float Radius, int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float CylinderLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);
		LineBatcher->DrawCylinder(Start, End, Radius, Segments, Color, CylinderLifeTime, SDPG_World, Thickness, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugCone(FVector const& Origin, FVector const& Direction, const float Length, const float AngleWidth, const float AngleHeight, int32 NumSides, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugConeInternal(Origin, Direction, Length, AngleWidth, AngleHeight,NumSides, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugConeInternal_Implementation(FVector const& Origin, FVector const& Direction, const float Length, const float AngleWidth, const float AngleHeight, int32 NumSides, FColor const& Color, const bool bPersistentLines, float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float ConeLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);
		LineBatcher->DrawCone(Origin, Direction, Length, AngleWidth, AngleHeight, NumSides, Color, ConeLifeTime, SDPG_World, Thickness, InstanceID);
	}	
}

void UControllerComponentDebugDraw::DrawDebugBox(FVector const& Center, FVector const& Extent, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugBoxInternal(Center, Extent, Rotation, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugBoxInternal_Implementation(FVector const& Center, FVector const& Box, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float BoxLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);
		LineBatcher->DrawBox(Center, Box, Rotation, Color, BoxLifeTime, SDPG_World, Thickness, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugCapsule(FVector const& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugCapsuleInternal(Center, HalfHeight, Radius, Rotation, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugCapsuleInternal_Implementation(FVector const& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float CapsuleLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);

		LineBatcher->DrawCapsule(Center, HalfHeight, Radius, Rotation, Color, CapsuleLifeTime, SDPG_World, Thickness, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugLine(FVector const& LineStart, FVector const& LineEnd, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugLineInternal(LineStart, LineEnd, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugLineInternal_Implementation(FVector const& LineStart, FVector const& LineEnd, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float LineLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);;
		LineBatcher->DrawLine(LineStart, LineEnd, Color, SDPG_World, Thickness, LineLifeTime, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugPoint(FVector const& Position, const float Size, FColor const& Color, const bool bPersistentLines, const float LifeTime, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugPointInternal(Position, Size, Color, bPersistentLines, LifeTime, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugPointInternal_Implementation(FVector const& Position, const float Size, FColor const& Color, const bool bPersistentLines, const float LifeTime, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float PointLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);
		LineBatcher->DrawPoint(Position, Color.ReinterpretAsLinear(), Size, SDPG_World, PointLifeTime, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugDirectionalArrow(FVector const& LineStart, FVector const& LineEnd, const float ArrowSize, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentLines || LifeTime > 0.f))
	{
		DrawDebugDirectionalArrowInternal(LineStart, LineEnd, ArrowSize, Color, bPersistentLines, LifeTime, Thickness, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugDirectionalArrowInternal_Implementation(FVector const& LineStart, FVector const& LineEnd, const float ArrowSize, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID)
{
	if (ULineBatchComponent* LineBatcher = GetDebugLineBatcher(ChannelID, bPersistentLines, LifeTime))
	{
		const float ArrowLifeTime = GetDebugLifeTime(LifeTime, bPersistentLines);

		LineBatcher->DrawDirectionalArrow(LineStart, LineEnd, ArrowSize, Color, ArrowLifeTime, SDPG_World, Thickness, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugText(const FString& Text, FVector const& Position, FColor const& Color, const bool bPersistentText, const float LifeTime, const bool bDrawShadow, const float FontScale, const uint32 ChannelID, const uint32 InstanceID)
{
	if (IsChannelEnabled(ChannelID) || (bPersistentText || LifeTime > 0.f))
	{
		const float TextLifeTime = GetDebugLifeTime(LifeTime, bPersistentText);
		DrawDebugTextInternal(Text, Position, Color, bPersistentText, TextLifeTime, bDrawShadow, FontScale, LifeTime == 0.f ? GFrameCounter : 0, ChannelID, InstanceID);
	}
}

void UControllerComponentDebugDraw::DrawDebugTextInternal_Implementation(const FString& Text, FVector const& Position, FColor const& Color, const bool bPersistentText, const float LifeTime, const bool bDrawShadow, const float FontScale, const uint64 CreationFrame, const uint32 ChannelID, const uint32 InstanceID)
{
	const float TextLifeTime = bPersistentText ? -1.0f : LifeTime;
	
	FDebugDrawText& DebugDrawText = DebugDrawTexts.Emplace_GetRef();
	DebugDrawText.DebugText = Text;
	DebugDrawText.DebugTextPosition = Position;
	DebugDrawText.TextColor = Color;
	DebugDrawText.TimeRemaining = TextLifeTime;
	DebugDrawText.bDrawShadow = bDrawShadow;
	DebugDrawText.FontScale = FontScale;
	DebugDrawText.ChannelID = ChannelID;
	DebugDrawText.InstanceID = InstanceID;
	DebugDrawText.CreationFrame = CreationFrame;

	if (CreationFrame != 0)
	{
		// Remove all debug text created before
		for (int32 Idx = DebugDrawTexts.Num() - 1; Idx >= 0; --Idx)
		{
			if (DebugDrawTexts[Idx].CreationFrame != 0 && DebugDrawTexts[Idx].CreationFrame < CreationFrame)
			{
				DebugDrawTexts.RemoveAtSwap(Idx);
			}
		}
	}

	SetComponentTickEnabled(true);
}

