// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigAssetReference.h"
#include "ControlRigTask.h"
#include "StructUtils/PropertyBag.h"
#include "Templates/NonNullPointer.h"
#include "Tools/ControlRigVariableMappings.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimOps/UAFControlRigAnimOp.h"

#if WITH_EDITORONLY_DATA
#include "Containers/Ticker.h"
#endif

#include "UAFControlRigNode.generated.h"

#define UE_API UAFCONTROLRIG_API

namespace UE::UAF::Editor
{
	class FControlRigDescCustomization;
}

namespace UE::UAF
{
	/**
	 * FUAFControlRigDesc
	 *
	 * Anim node to apply and run a Control Rig asset.
	 * 
	 * CRITICAL NOTE: To handle a ControlRig asset that isn't yet loaded in the editor, we defer the refresh (see below).
	 *                It means that while this type can be safely copied and moved, it cannot be trivially relocated via
	 *                memcpy. DO NOT USE THIS TYPE INSIDE A TArray OR TMap OR A SIMILAR UE CONTAINER!
	 *                Instead, wrap the type with TInstancedStruct<FUAFControlRigDesc>.
	 */
	USTRUCT(DisplayName = "Control Rig")
	struct FUAFControlRigDesc : public FUAFAnimNodeDesc
#if CPP
		, public IUAFAnimNodeDescHasAsset
#endif
	{
		GENERATED_BODY()

		// Optional input
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFAnimNodeDescEx Input;

	private:
		UPROPERTY(EditAnywhere, Category = Properties, DisplayName = "Control Rig", meta = (DisallowCreateNew))
		FControlRigAssetStrongReference ControlRigReference;

#if WITH_EDITORONLY_DATA
		// Skeleton to use as source to extract the Rig Controls. If null, the system will use the preview skeleton that was used to create the rig.
		UPROPERTY(EditAnywhere, Category = Properties)
		TObjectPtr<USkeleton> Skeleton;
#endif

	public:
		UPROPERTY(EditAnywhere, Category = Properties)
		FUAFControlRigSettings Settings;

		// Returns the ControlRig reference
		const FControlRigAssetStrongReference& GetControlRigReference() const;

		// Sets the ControlRig reference
		void SetControlRigReference(const FControlRigAssetStrongReference& Reference);

#if WITH_EDITORONLY_DATA
		// Returns the skeleton used to source Rig Controls
		USkeleton* GetSkeleton() const;

		// Sets the skeleton used to source Rig Controls
		void SetSkeleton(USkeleton* Skeleton);
#endif

#if WITH_EDITOR
		// Returns the preview skeleton
		UE_API USkeleton* GetPreviewSkeleton() const;
#endif

		// FUAFAnimNodeData impl
		UE_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack) override;

		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
		UE_API virtual FName GetAssetPropertyName() const override;

#if WITH_EDITORONLY_DATA
		// Rebuilds our cached data if an earlier refresh had to be deferred because the ControlRig asset
		// wasn't loaded yet. Game thread only, and safe to call when nothing is pending.
		UE_API void ConditionalRefresh();

		// StructOps API
		UE_API void PostSerialize(const FArchive& Ar);
		UE_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
#endif

	private:
#if WITH_EDITORONLY_DATA
		// Rebuilds the property bindings for external variables and exposed controls, arming a deferred
		// retry if the rebuild cannot run yet
		UE_API void Refresh();
#endif

		//////////////////////////////////////////////////////////////////////////
		// Properties below are generated from the selected ControlRigReference

		UPROPERTY()
		TArray<FName> ExposedPropertyVariableNames;

		UPROPERTY()
		TArray<FName> ExposedPropertyControlNames;

		UPROPERTY()
		TArray<ERigControlType> ExposedPropertyControlTypes;

		// Holds our exposed bindings and their default values (e.g. FBindableBool)
		UPROPERTY(EditAnywhere, Category = Properties, meta = (FixedLayout, ShowOnNode))
		FInstancedPropertyBag InputBindings;

		// Holds our default binding values
		UPROPERTY()
		FInstancedPropertyBag InputDefaults;

#if WITH_EDITORONLY_DATA
		/**
		 * FDeferredRefresh
		 *
		 * Keeps a deferred refresh of the owning desc pending on the core ticker, for as long as that desc's
		 * ControlRig asset isn't loaded yet.
		 *
		 * RigVM and the UAF editor data defer their own post-load work through
		 * FCoreUObjectDelegates::OnEndLoadPackage (see UUAFRigVMAssetEditorData::HandlePackageDone). We
		 * cannot: those are UObjects with a lifetime to bind to, whereas a desc is a struct whose
		 * PostSerialize can run on the async loading thread, where registering a multicast delegate is not
		 * safe. FTSTicker can be requested from any thread, always ticks on the game thread, and also covers
		 * duplication and paste, which never end-load a package.
		 *
		 * A pending refresh is also what marks the owning desc's cached data stale, so there is no separate
		 * flag to keep in step with the registration.
		 *
		 * Nested and private because GetOwner() assumes this type only ever exists as the DeferredRefresh
		 * member of a FUAFControlRigDesc. Any other use of it would compile and then walk off an address
		 * that isn't a desc.
		 */
		struct FDeferredRefresh
		{
			FDeferredRefresh() = default;

			// A ticker is bound to a single address, so it is never shared with, nor transferred to, another
			// desc. These reproduce the source's pending state at our own address instead
			UE_API FDeferredRefresh(const FDeferredRefresh& Other);
			UE_API FDeferredRefresh(FDeferredRefresh&& Other);
			UE_API FDeferredRefresh& operator=(const FDeferredRefresh& Other);
			UE_API FDeferredRefresh& operator=(FDeferredRefresh&& Other);
			UE_API ~FDeferredRefresh();

			// Requests a refresh to run on the game thread (via core ticker)
			// Callable from any thread, though not concurrently on the same instance.
			// A no-op if a refresh is already pending
			void Request();

			// Cancels a pending refresh. Blocks until the refresh returns if it is executing on another thread
			void Cancel();

			// Whether or not a refresh is pending
			bool IsPending() const;

		private:
			// Recovers the desc that owns this member from our own address. Only valid once that desc is
			// fully constructed, which is why the copy and move operations read Other rather than the owner
			FUAFControlRigDesc& GetOwner();

			bool Tick(float DeltaTime);

			FTSTicker::FDelegateHandle TickerHandle;
		};

		// If we load this struct before the ControlRig asset, we cannot refresh our properties. When that
		// happens, this retries on the game thread until it can, and having a refresh pending is our single
		// source of truth for "our cached data is stale".
		FDeferredRefresh DeferredRefresh;
#endif

		friend class FUAFControlRig;
		friend Editor::FControlRigDescCustomization;
	};

	class FUAFControlRig : public FUAFAnimNode
	{
	public:
		UE_API explicit FUAFControlRig(FUAFAnimGraphUpdateContext& Context, const FUAFControlRigDesc& NodeDesc);
		UE_API ~FUAFControlRig();

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API static void AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector);

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	private:
		UControlRig* CreateControlRig(UObject* AnimContext, USkeletalMeshComponent* BindableObject, const FControlRigAssetStrongReference& ControlRigAssetReference);
		void InitializeControlRig(UControlRig* ControlRig);
		void DestroyControlRig();

		USkeletalMeshComponent* GetBindableObject(const FUAFAnimGraphUpdateContext& Context);
		bool SetBindableObject(TNonNullPtr<UControlRig> ControlRig, UObject* InAnimContext, USkeletalMeshComponent* BindableObject);

		void HandleOnInitialized_AnyThread(URigVMHost*, const FName&);

		void InitializeExposedVariables();
		void InitializeExposedControls();
		void MapUAFVariablesToControlRig(const FUAFAnimGraphUpdateContext& Context);

		void EvaluateInputBindings(const FUAFAnimGraphUpdateContext& Context);

		const FUAFControlRigDesc& NodeDesc;
		bool bIsFirstUpdate = true;

		FDelegateHandle OnInitializedHandle;

		FControlRigVariableMappings::FCustomPropertyMappings PropertyMappings;

		// Holds our cached state for our inputs (external variables/controls that are mapped)
		FInstancedPropertyBag CachedInputs;

		FUAFControlRigAnimOp AnimOp;

#if WITH_EDITOR
		void OnObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);

		FDelegateHandle OnObjectsReinstancedHandle;
		bool bRefreshBindableObject = false;
		bool bReinitializeControlRig = false;
		bool bRegenerateVariableMappings = false;
#endif
	};

	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline const FControlRigAssetStrongReference& FUAFControlRigDesc::GetControlRigReference() const
	{
		return ControlRigReference;
	}

	inline void FUAFControlRigDesc::SetControlRigReference(const FControlRigAssetStrongReference& Reference)
	{
		ControlRigReference = Reference;

#if WITH_EDITOR
		Refresh();
#endif
	}

#if WITH_EDITORONLY_DATA
	inline USkeleton* FUAFControlRigDesc::GetSkeleton() const
	{
		return Skeleton;
	}

	inline void FUAFControlRigDesc::SetSkeleton(USkeleton* InSkeleton)
	{
		Skeleton = InSkeleton;

		Refresh();
	}
#endif
}

#if WITH_EDITORONLY_DATA
template<>
struct TStructOpsTypeTraits<UE::UAF::FUAFControlRigDesc> : TStructOpsTypeTraitsBase2<UE::UAF::FUAFControlRigDesc>
{
	enum
	{
		WithPostSerialize = true,
		WithImportTextItem = true,
	};
};
#endif

#undef UE_API
