// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshDefaultModifierStackUserData.h"

#include "Engine/SkeletalMesh.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackImpl.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "EntitySkeletalAnimation.h"
#include "Assets/AssetTypes.h"

verse::modifier_stack* USkeletalMeshDefaultModifierStackUserData::GetDefaultModifierStack() const
{
	return Cast<verse::modifier_stack>(DefaultModifiers);
}

verse::modifier_stack* USkeletalMeshDefaultModifierStackUserData::GetOrCreateDefaultModifierStack()
{
	if (verse::modifier_stack* Existing = GetDefaultModifierStack())
	{
		return Existing;
	}

	verse::modifier_stack* NewStack = NewObject<verse::modifier_stack>(this);
	DefaultModifiers = NewStack;
	return NewStack;
}

bool USkeletalMeshDefaultModifierStackUserData::HasAnyModifiers() const
{
	verse::modifier_stack* Stack = GetDefaultModifierStack();
	return Stack != nullptr && Stack->GetNumStackEntries() > 0;
}

void USkeletalMeshDefaultModifierStackUserData::AddToOrRemoveFromMesh()
{
	USkeletalMesh* OwningMesh = GetTypedOuter<USkeletalMesh>();
	if (OwningMesh == nullptr)
	{
		return;
	}

	const bool bWantAttached = HasAnyModifiers();
	const bool bAttached = (OwningMesh->GetAssetUserDataOfClass(StaticClass()) == this);

	if (bWantAttached && !bAttached)
	{
		// First modifier added: start persisting this user data on the mesh.
		ClearFlags(RF_Transient);
		OwningMesh->AddAssetUserData(this);
		OwningMesh->MarkPackageDirty();
	}
	else if (!bWantAttached && bAttached)
	{
		// Last modifier removed: drop the user data entirely so nothing is persisted.
		OwningMesh->RemoveUserDataOfClass(StaticClass());
		SetFlags(RF_Transient);
		OwningMesh->MarkPackageDirty();
	}
}

void USkeletalMeshDefaultModifierStackUserData::ReadFromStack()
{
	PersistedModifiers.Reset();

	verse::modifier_stack* Stack = GetDefaultModifierStack();
	if (Stack == nullptr)
	{
		return;
	}

	const int32 NumEntries = Stack->GetNumStackEntries();
	for (int32 Index = 0; Index < NumEntries; ++Index)
	{
		const TOptional<FVerseModifierStackEntry> Entry = Stack->GetStackEntry(Index);
		if (!Entry.IsSet())
		{
			continue;
		}

		UObject* ModifierObject = Entry->GetModifier().GetObject().Get();
		if (ModifierObject == nullptr)
		{
			continue;
		}

		FSkeletalMeshDefaultModifierDesc Desc;
		Desc.ModifierClass = FSoftClassPath(ModifierObject->GetClass());

		if (const verse::skeletal_animation* SkelAnim = Cast<verse::skeletal_animation>(ModifierObject))
		{
			if (verse::asset* Asset = SkelAnim->GetAsset().Get())
			{
				Desc.AnimationAsset = Asset->GetSoftObjectPtr().ToSoftObjectPath();
			}
		}

		PersistedModifiers.Add(Desc);
	}
}

bool USkeletalMeshDefaultModifierStackUserData::WriteToStack(verse::modifier_stack* TargetStack) const
{
	if (TargetStack == nullptr)
	{
		return false;
	}

	TArray<UClass*> ResolvedClasses;
	ResolvedClasses.Reserve(PersistedModifiers.Num());
	for (const FSkeletalMeshDefaultModifierDesc& Desc : PersistedModifiers)
	{
		UClass* ModifierClass = Desc.ModifierClass.TryLoadClass<UObject>();
		if (ModifierClass == nullptr)
		{
			return false;
		}
		ResolvedClasses.Add(ModifierClass);
	}

	for (int32 Index = 0; Index < PersistedModifiers.Num(); ++Index)
	{
		TargetStack->AddModifierByClass(ResolvedClasses[Index]);
	}
	return true;
}

void USkeletalMeshDefaultModifierStackUserData::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);

	// Don't capture while a non-empty on-disk descriptor still awaits its rebuild into the live stack.
	if (!bLiveStackRebuilt && PersistedModifiers.Num() > 0)
	{
		return;
	}

	ReadFromStack();
}

void USkeletalMeshDefaultModifierStackUserData::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	// Always provide the live stack object.
	GetOrCreateDefaultModifierStack();

	// Until the lazy build has happened, a non-empty descriptor is the authority and must not be
	// captured over by PreSave.
	bLiveStackRebuilt = (PersistedModifiers.Num() == 0);
#endif // WITH_EDITOR
}

#if WITH_EDITOR
void USkeletalMeshDefaultModifierStackUserData::EnsureLiveStack()
{
	GetOrCreateDefaultModifierStack();

	if (!bLiveStackRebuilt)
	{
		// Fails harmlessly while the per-anim Verse classes aren't built yet; retried on next call.
		bLiveStackRebuilt = WriteToStack(GetDefaultModifierStack());
	}
}
#endif // WITH_EDITOR

#if WITH_EDITOR
void USkeletalMeshDefaultModifierStackUserData::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	AddToOrRemoveFromMesh();
}
#endif // WITH_EDITOR
