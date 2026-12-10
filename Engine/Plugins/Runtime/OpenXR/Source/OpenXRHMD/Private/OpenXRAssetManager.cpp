// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OpenXRAssetManager.h"
#include "OpenXRHMD.h"
#include "OpenXRCore.h"
#include "IOpenXRExtensionPlugin.h"
#include "Engine/StaticMesh.h"
#include "Components/StaticMeshComponent.h"
#include "UObject/SoftObjectPath.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "OpenXRAssetDirectory.h"
#include "UObject/GCObject.h"
#include "UObject/SoftObjectPtr.h"

/* FOpenXRAssetDirectory
 *****************************************************************************/

#if WITH_EDITORONLY_DATA
class FOpenXRAssetRepo : public FGCObject, public TArray<TObjectPtr<UObject>>
{
public:
	// made an on-demand singleton rather than a static global, to avoid issues with FGCObject initialization
	static FOpenXRAssetRepo& Get()
	{
		static FOpenXRAssetRepo AssetRepository;
		return AssetRepository;
	}

	UObject* LoadAndAdd(const FSoftObjectPath& AssetPath)
	{
		UObject* AssetObj = AssetPath.TryLoad();
		if (AssetObj != nullptr)
		{
			AddUnique(AssetObj);
		}
		return AssetObj;
	}

public:
	//~ FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddReferencedObjects(*this);
	}
	virtual FString GetReferencerName() const override
	{
		return TEXT("FOpenXRAssetRepo");
	}
};

void FOpenXRAssetDirectory::LoadForCook()
{
	FOpenXRAssetRepo& AssetRepo = FOpenXRAssetRepo::Get();
	// Query all extension plugins for controller models
	TArray<IOpenXRExtensionPlugin*> ExtModules = IModularFeatures::Get().GetModularFeatureImplementations<IOpenXRExtensionPlugin>(IOpenXRExtensionPlugin::GetModularFeatureName());
	for (IOpenXRExtensionPlugin* Plugin : ExtModules)
	{
		TArray<FSoftObjectPath> Paths;
		Plugin->GetControllerModelsForCooking(Paths);
		for (const FSoftObjectPath& AssetPath : Paths)
		{
			AssetRepo.LoadAndAdd(AssetPath);
		}
	}
}

void FOpenXRAssetDirectory::ReleaseAll()
{
	FOpenXRAssetRepo::Get().Empty();
}
#endif // WITH_EDITORONLY_DATA


/* FOpenXRAssetManager
*****************************************************************************/

FOpenXRAssetManager::FOpenXRAssetManager(XrInstance Instance, FOpenXRHMD* InHMD)
	: OpenXRHMD(InHMD)
{
	IModularFeatures::Get().RegisterModularFeature(IXRSystemAssets::GetModularFeatureName(), this);

	XR_ENSURE(xrStringToPath(Instance, "/user/hand/left", &LeftHand));
	XR_ENSURE(xrStringToPath(Instance, "/user/hand/right", &RightHand));
}

FOpenXRAssetManager::~FOpenXRAssetManager()
{
	IModularFeatures::Get().UnregisterModularFeature(IXRSystemAssets::GetModularFeatureName(), this);
}

bool FOpenXRAssetManager::EnumerateRenderableDevices(TArray<int32>& DeviceListOut)
{
	return OpenXRHMD->EnumerateTrackedDevices(DeviceListOut, EXRTrackedDeviceType::Controller);
}

int32 FOpenXRAssetManager::GetDeviceId(EControllerHand ControllerHand)
{
	XrPath Target = (ControllerHand == EControllerHand::Right) ? RightHand : LeftHand;

	TArray<int32> DeviceList;
	if (OpenXRHMD->EnumerateTrackedDevices(DeviceList, EXRTrackedDeviceType::Controller))
	{
		if (ControllerHand == EControllerHand::AnyHand)
		{
			return DeviceList[0];
		}

		for (int32 i = 0; i < DeviceList.Num(); i++)
		{
			if (OpenXRHMD->GetTrackedDevicePath(i) == Target)
			{
				return i;
			}
		}
	}
	return INDEX_NONE;
}

UPrimitiveComponent* FOpenXRAssetManager::CreateRenderComponent(const int32 DeviceId, AActor* Owner, EObjectFlags Flags, const bool /*bForceSynchronous*/, const FXRComponentLoadComplete& OnLoadComplete)
{
	XrInstance Instance = OpenXRHMD->GetInstance();
	XrSession Session = OpenXRHMD->GetSession();
	XrPath DevicePath = OpenXRHMD->GetTrackedDevicePath(DeviceId);
	if (!Session || !DevicePath || !OpenXRHMD->IsRunning())
	{
		OnLoadComplete.ExecuteIfBound(nullptr);
		return nullptr;
	}

	XrInteractionProfileState Profile;
	Profile.type = XR_TYPE_INTERACTION_PROFILE_STATE;
	Profile.next = nullptr;
	if (XR_FAILED(xrGetCurrentInteractionProfile(Session, DevicePath, &Profile)))
	{
		// Often fails before action sets are attached or the user path has an interaction profile.
		OnLoadComplete.ExecuteIfBound(nullptr);
		return nullptr;
	}

	// Let any extension plugin build a runtime-loaded render component first. DeviceSpace is the
	// engine's grip-pose XrSpace; passed so plugins can resolve a static model→grip offset without
	// relying on the MotionControllerComponent's per-tick transform.
	const XrSpace DeviceSpace = OpenXRHMD->GetTrackedDeviceSpace(DeviceId);
	for (IOpenXRExtensionPlugin* Plugin : OpenXRHMD->GetExtensionPlugins())
	{
		if (UPrimitiveComponent* C = Plugin->CreateControllerModelComponent(
			Instance, Profile.interactionProfile, DevicePath, DeviceSpace, Owner, Flags))
		{
			OnLoadComplete.ExecuteIfBound(C);
			return C;
		}
	}

	UPrimitiveComponent* BuiltIn = CreateBuiltInRenderComponentInternal(DeviceId, Owner, Flags);
	OnLoadComplete.ExecuteIfBound(BuiltIn);
	return BuiltIn;
}

UPrimitiveComponent* FOpenXRAssetManager::CreateBuiltInRenderComponent(const int32 DeviceId, AActor* Owner, EObjectFlags Flags, const bool /*bForceSynchronous*/, const FXRComponentLoadComplete& OnLoadComplete)
{
	UPrimitiveComponent* BuiltIn = CreateBuiltInRenderComponentInternal(DeviceId, Owner, Flags);
	OnLoadComplete.ExecuteIfBound(BuiltIn);
	return BuiltIn;
}

UPrimitiveComponent* FOpenXRAssetManager::CreateBuiltInRenderComponentInternal(const int32 DeviceId, AActor* Owner, EObjectFlags Flags)
{
	XrInstance Instance = OpenXRHMD->GetInstance();
	XrSession Session = OpenXRHMD->GetSession();
	XrPath DevicePath = OpenXRHMD->GetTrackedDevicePath(DeviceId);
	if (!Session || !DevicePath || !OpenXRHMD->IsRunning())
	{
		return nullptr;
	}

	XrInteractionProfileState Profile;
	Profile.type = XR_TYPE_INTERACTION_PROFILE_STATE;
	Profile.next = nullptr;
	if (XR_FAILED(xrGetCurrentInteractionProfile(Session, DevicePath, &Profile)))
	{
		return nullptr;
	}

	FSoftObjectPath DeviceMeshPath;
	for (IOpenXRExtensionPlugin* Plugin : OpenXRHMD->GetExtensionPlugins())
	{
		if (Plugin->GetControllerModel(Instance, Profile.interactionProfile, DevicePath, DeviceMeshPath))
		{
			break;
		}
		DeviceMeshPath.Reset();
	}

	if (DeviceMeshPath.IsNull())
	{
		return nullptr;
	}

	UObject* DeviceMesh = DeviceMeshPath.TryLoad();
	UStaticMesh* AsStaticMesh = Cast<UStaticMesh>(DeviceMesh);
	if (!AsStaticMesh)
	{
		return nullptr;
	}

	const FName ComponentName = MakeUniqueObjectName(Owner, UStaticMeshComponent::StaticClass(),
		*FString::Printf(TEXT("%s_Device%d"), TEXT("OpenXR"), DeviceId));
	UStaticMeshComponent* MeshComponent = NewObject<UStaticMeshComponent>(Owner, ComponentName, Flags);
	MeshComponent->SetStaticMesh(AsStaticMesh);
	return MeshComponent;
}
