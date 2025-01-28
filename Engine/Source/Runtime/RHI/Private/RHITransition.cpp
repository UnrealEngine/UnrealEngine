// Copyright Epic Games, Inc. All Rights Reserved.

#include "RHITransition.h"
#include "DynamicRHI.h"

uint64 GRHITransitionPrivateData_SizeInBytes = 0;
uint64 GRHITransitionPrivateData_AlignInBytes = 0;

FRHIViewableResource* GetViewableResource(const FRHITransitionInfo& Info)
{
	switch (Info.Type)
	{
		case FRHITransitionInfo::EType::Buffer:
		{
			return Info.Buffer;
		}

		case FRHITransitionInfo::EType::Texture:
		{
			if (!Info.Texture)
			{
				return nullptr;
			}

			FRHITextureReference* TextureReference = Info.Texture->GetTextureReference(); 
			if (TextureReference)
			{
				return TextureReference->GetReferencedTexture();
			}

			return Info.Texture;
		}

		case FRHITransitionInfo::EType::UAV:
		{
			return Info.UAV ? Info.UAV->GetResource() : nullptr;
		}
	}

	return nullptr;
}

void FRHITransition::CleanupInfoData() const
{
	checkSlow(CreationInfoData != nullptr);
	CreationInfoData->~FRHITransitionCreateInfoData();
	FRHICmdListBaseLinearAllocator::Free(CreationInfoData);
	CreationInfoData = nullptr;
}

void FRHITransition::CreatePlatformTransition(bool bCleanupInfoData) const
{
	checkSlow(GRHIGlobals.EnableHighLevelTransitionPatching);
	if (IsPlatformLevelCreated() == false)
	{
		GDynamicRHI->RHICreateTransition(const_cast<FRHITransition*>(this), CreationInfoData->GetCreationInfo());
		EnumAddFlags(Flags, ETransitionFlag::PlatformLevelCreated);

		if (bCleanupInfoData)
		{
			CleanupInfoData();
		}
	}
}

void FRHITransition::CreatePlatformTransitionThreadSafe(bool bCleanupInfoData) const
{
	checkSlow(GRHIGlobals.EnableHighLevelTransitionPatching);
	
	UE::TUniqueLock Lock(TransitionCreationMutex);

	CreatePlatformTransition(bCleanupInfoData);
}

void FRHITransition::Cleanup() const
{
	FRHITransition* Transition = const_cast<FRHITransition*>(this);
	RHIReleaseTransition(Transition);
	checkSlow((CreationInfoData == nullptr) || GRHIGlobals.NeedsAllPlanes);

	// Explicit destruction of the transition.
	Transition->~FRHITransition();
	FRHICmdListBaseLinearAllocator::Free(Transition);
}