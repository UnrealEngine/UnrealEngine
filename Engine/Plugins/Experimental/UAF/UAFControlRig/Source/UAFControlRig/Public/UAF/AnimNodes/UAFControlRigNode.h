// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ControlRigAssetReference.h"
#include "ControlRigTask.h"
#include "StructUtils/PropertyBag.h"
#include "Tools/ControlRigVariableMappings.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "UAF/AnimOps/UAFControlRigAnimOp.h"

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
		UE_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId Id) override;

		// IAnimNodeDataHasAsset impl
		UE_API virtual UObject* GetAsset() const override;
		UE_API virtual FName GetAssetPropertyName() const override;

#if WITH_EDITORONLY_DATA
		// StructOps API
		UE_API void PostSerialize(const FArchive& Ar);
		UE_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
#endif

	private:
#if WITH_EDITORONLY_DATA
		// Rebuilds the property bindings for external variables and exposed controls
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
		UPROPERTY(EditAnywhere, Category = Properties, meta = (FixedLayout))
		FInstancedPropertyBag InputBindings;

		// Holds our default binding values
		UPROPERTY()
		FInstancedPropertyBag InputDefaults;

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
		bool SetBindableObject(UObject* InAnimContext, USkeletalMeshComponent* BindableObject);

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
