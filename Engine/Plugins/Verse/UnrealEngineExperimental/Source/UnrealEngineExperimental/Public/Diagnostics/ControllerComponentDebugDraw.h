// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Components/ControllerComponent.h"

#include "ControllerComponentDebugDraw.generated.h"

class ULineBatchComponent;

USTRUCT()
struct FPersistentLineBatcher
{
	GENERATED_BODY()
	
	UPROPERTY(Transient)
	TObjectPtr<ULineBatchComponent> PersistentLineBatcher;

	uint32 ChannelID = 0;
};

USTRUCT()
struct FDebugDrawText
{
	GENERATED_BODY()

	/** Position of the text to display */
	UPROPERTY()
	FVector DebugTextPosition = FVector::ZeroVector;

	/** Text to display */
	UPROPERTY()
	FString DebugText;

	/** Time remaining for the debug text, -1.f == infinite */
	UPROPERTY(transient)
	float TimeRemaining = 0.f;

	/** Text color */
	UPROPERTY()
	FColor TextColor = FColor::White;

	/** Whether to draw a shadow for the text */
	UPROPERTY()
	uint32 bDrawShadow:1 = false;

	/** Scale to apply to font when rendering */
	UPROPERTY()
	float FontScale = 1.f;

	uint64 CreationFrame = 0;

	uint32 ChannelID = 0;
	uint32 InstanceID = 0;
};

UCLASS(MinimalAPI)
class UControllerComponentDebugDraw : public UControllerComponent
{
    GENERATED_BODY()

public:

	UNREALENGINEEXPERIMENTAL_API static UControllerComponentDebugDraw* GetDebugDraw(const APlayerController& PC);
	
	UNREALENGINEEXPERIMENTAL_API static bool CanInitializeDebugDraw(const APlayerController& PC);

	static void ActivateDebugDraw() { bIsDebugDrawActive = true; }
	static bool IsDebugDrawActive() { return bIsDebugDrawActive;}

	/** Takes optionally a BP class to create the Debug Draw Controller Component */
	UNREALENGINEEXPERIMENTAL_API static UControllerComponentDebugDraw* InitializeDebugDraw(APlayerController& PC, const FSoftClassPath& SoftClassPath = FSoftClassPath{});
	
	UNREALENGINEEXPERIMENTAL_API UControllerComponentDebugDraw(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(NetMulticast, Reliable)
	UNREALENGINEEXPERIMENTAL_API void SetDebugDrawEnabled(const bool bEnabled, const uint32 ChannelID = 0);
	
	bool IsDebugDrawEnabled() const { return bIsDebugDrawEnabled; }

	UNREALENGINEEXPERIMENTAL_API void DrawDebugSphere(FVector const& Center, const float Radius, const int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugCylinder(FVector const& Start, FVector const& End, const float Radius, const int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugCone(FVector const& Origin, FVector const& Direction, const float Length, const float AngleWidth, const float AngleHeight, const int32 NumSides, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugBox(FVector const& Center, FVector const& Extent, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines , const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugCapsule(FVector const& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugLine(FVector const& LineStart, FVector const& LineEnd, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugPoint(FVector const& Position, const float Size, FColor const& Color, const bool bPersistentLines, const float LifeTime, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugDirectionalArrow(FVector const& LineStart, FVector const& LineEnd, const float ArrowSize, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);
	UNREALENGINEEXPERIMENTAL_API void DrawDebugText(const FString& Text, FVector const& Position, FColor const& Color, const bool bPersistentText, const float LifeTime, bool bDrawShadow, float FontScale, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	UNREALENGINEEXPERIMENTAL_API void ClearChannel(const uint32 ChannelID);

	UFUNCTION(Client, Reliable)
	UNREALENGINEEXPERIMENTAL_API void Clear(const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	UNREALENGINEEXPERIMENTAL_API void Reset(const uint32 ChannelID);
	
	UNREALENGINEEXPERIMENTAL_API virtual void OnUnregister() override;

	virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction *ThisTickFunction) override;

protected:

	bool IsChannelEnabled(const uint32 ChannelID) const;
	float GetDebugLifeTime(const float LifeTime, const bool bPersistent) const;

	UPROPERTY(Transient)
	TArray<FPersistentLineBatcher> PersistentLineBatchers;

	UPROPERTY(Transient)
	TArray<FDebugDrawText> DebugDrawTexts;

	TMap<uint32, bool> EnabledChannels;
	bool bIsDebugDrawEnabled = false;
	
	UNREALENGINEEXPERIMENTAL_API static bool bIsDebugDrawActive;

	UFUNCTION(Client, Reliable)
	void DrawDebugSphereInternal(FVector const& Center, const float Radius, const int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime,const  float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugCylinderInternal(FVector const& Start, FVector const& End, const float Radius, int32 Segments, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugConeInternal(FVector const& Origin, FVector const& Direction, const float Length, const float AngleWidth, const float AngleHeight, int32 NumSides, FColor const& Color, const bool bPersistentLines, const float LifeTime,  float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugBoxInternal(FVector const& Center, FVector const& Extent, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime,  float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugCapsuleInternal(FVector const& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugLineInternal(FVector const& LineStart, FVector const& LineEnd, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugPointInternal(FVector const& Position, const float Size, FColor const& Color, const bool bPersistentLines, const float LifeTime, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugDirectionalArrowInternal(FVector const& LineStart, FVector const& LineEnd, const float ArrowSize, FColor const& Color, const bool bPersistentLines, const float LifeTime, const float Thickness, const uint32 ChannelID, const uint32 InstanceID);

	UFUNCTION(Client, Reliable)
	void DrawDebugTextInternal(const FString& Text, FVector const& Position, FColor const& Color, const bool bPersistentText, const float LifeTime, bool bDrawShadow, float FontScale, const uint64 CreationFrame, const uint32 ChannelID, const uint32 InstanceID);

	
	ULineBatchComponent* GetDebugLineBatcher(const uint32 ChannelID, bool bPersistentLines, const float LifeTime);
};

