// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "GameplayTagContainer.h"
#include "NativeGameplayTags.h"
#include "PropertyBindingBindingCollectionOwner.h"
#include "PropertyBindingPath.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicExecutor.h"
#include "UObject/NameTypes.h"

#include "SubsonicEventCollection.generated.h"

#define UE_API SUBSONIC_API

namespace UE::Subsonic
{
	// Forward Declarations
	struct FActionHandle;

	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_SubsonicEventCorePlay)
	UE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_SubsonicEventCoreStop)

	USTRUCT(MinimalAPI, BlueprintType, meta = (Abstract, Hidden))
	struct FSubsonicEventActionBase
	{
		GENERATED_BODY()

		virtual ~FSubsonicEventActionBase() = default;

	protected:
		virtual void Execute(const FSubsonicExecutor& InExecutor, const FActionHandle& InHandle) const { }

		friend struct FSubsonicEvent;
	};

	USTRUCT(MinimalAPI, BlueprintType)
	struct FSubsonicEvent
	{
		GENERATED_BODY()

		virtual ~FSubsonicEvent() = default;

	private:
		friend struct FSubsonicExecutor;

		// Called by executor, iterates through all actions on the given event definition.
		// Asserts if the provided executor and handle have mismatched collection contexts.
		UE_INTERNAL void Execute(const FSubsonicExecutor& InExecutor, const FEventHandle& InHandle) const;

	public:
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TArray<TInstancedStruct<FSubsonicEventActionBase>> Actions;
	};


	USTRUCT(MinimalAPI, BlueprintType)
	struct FSubsonicEventCollectionDefinition final
	{
		GENERATED_BODY()

		// Generates empty, invalid event collection. Required to be public
		// to support UObject reflection. To produce a valid definition natively
		// without UObject support, call static Create function below.
		FSubsonicEventCollectionDefinition() = default;

		FSubsonicEventCollectionDefinition(FSubsonicEventCollectionDefinition&& Definition);
		FSubsonicEventCollectionDefinition(const FSubsonicEventCollectionDefinition& Definition) = delete;

		FSubsonicEventCollectionDefinition& operator =(FSubsonicEventCollectionDefinition&& Definition);
		FSubsonicEventCollectionDefinition& operator =(const FSubsonicEventCollectionDefinition& Definition) = delete;

		~FSubsonicEventCollectionDefinition();

		// Create a collection definition with a valid transient Id for tracking
		// within the Subsonic System. Used to create and register definitions
		// outside of UObject reflection.
		static FSubsonicEventCollectionDefinition Create(FName Name, TMap<FGameplayTag, FSubsonicEvent> InEvents);

		UE_API bool IsValid() const;
		UE_API uint32 GetCollectionId() const;
		UE_API const TMap<FGameplayTag, FSubsonicEvent>& GetEvents() const;

		// Returns Id of invalid (default constructed or unregistered/reset collection).
		UE_API static uint32 GetInvalidId();

#if WITH_EDITOR
		UE_API static FName GetEventsPropertyName();
		UE_API static FName GetParametersPropertyName();
#endif // WITH_EDITOR

	private:
		// Register's the given collection with the Subsonic Subsystem.
		UE_INTERNAL void Register(const FCollectionHandle& InHandle);

		// Unregisters collection, leaving it in clear, invalid state.
		UE_INTERNAL void Unregister();

		// Unique Collection Id assigned post
		// initialization of struct properties
		// or via static initializer
		// Independent from UObject identifier to
		// allow for transient construction without
		// having to utilize UObject wrapper.
		uint32 CollectionId = INDEX_NONE;

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Events", meta = (AllowPrivateAccess))
		TMap<FGameplayTag, FSubsonicEvent> Events;

#if WITH_EDITORONLY_DATA
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FInstancedPropertyBag Parameters;
#endif // WITH_EDITORONLY_DATA

// 		UPROPERTY(VisibleAnywhere, Category = "Subsonic", AdvancedDisplay)
// 		FSubsonicParameterBindingCollection Bindings;

		void AssignId();

		friend class USubsonicEventCollection;
	};

	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicEventCollection final : public UObject
	{
		GENERATED_BODY()

	public:
		UE_API const FSubsonicEventCollectionDefinition& GetDefinition() const;

#if WITH_EDITOR
		UE_API static FName GetDefinitionPropertyName();
#endif // WITH_EDITOR

		UE_API FCollectionHandle GetHandle() const;
		UE_API void SetDefinition(FSubsonicEventCollectionDefinition&& Definition);

	private:
		UPROPERTY(EditAnywhere, Category = "Subsonic", meta = (ShowOnlyInnerProperties))
		FSubsonicEventCollectionDefinition CollectionDefinition;

		virtual void PostInitProperties() override;
		virtual void PostLoad() override;
		virtual void BeginDestroy() override;
	};

	// Executor handle for a Subsonic Event Collection.
	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicEventCollectionExecutor final : public UObject
	{
		GENERATED_BODY()

	public:
		const USubsonicEventCollection* GetCollection() const;
		const USubsonicEventCollection& GetCollectionChecked() const;
		const FSubsonicExecutor& GetExecutor() const;
		bool IsValid() const;

		virtual void BeginDestroy() override;

	private:
		UPROPERTY(Transient, BlueprintReadOnly, Category = "Subsonic", meta = (AllowPrivateAccess))
		TObjectPtr<const USubsonicEventCollection> Collection;

		FSubsonicExecutor Executor = FSubsonicExecutor::GetInvalid();

		friend class USubsonicSubsystem;
	};
} // namespace UE::Subsonic

// Required to be in global namespace still for UHT compatibility with namespaced Unreal reflected types
template <>
struct TStructOpsTypeTraits<UE::Subsonic::FSubsonicEventCollectionDefinition>
	: public TStructOpsTypeTraitsBase2<UE::Subsonic::FSubsonicEventCollectionDefinition>
{
	enum { WithCopy = false };
};
#undef UE_API // SUBSONIC_API
