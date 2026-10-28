// Copyright Epic Games, Inc. All Rights Reserved.

#include "ControlRigAssetReferenceLibrary.h"

bool UControlRigAssetReferenceLibrary::IsControlRigStrongReferenceValid(const FControlRigAssetStrongReference& InRef)
{
	return InRef.IsValid();
}

bool UControlRigAssetReferenceLibrary::IsControlRigSoftReferenceValid(const FControlRigAssetSoftReference& InRef)
{
	return InRef.IsValid();
}

FControlRigAssetStrongReference UControlRigAssetReferenceLibrary::GetStrongReferenceFromSoftReference(const FControlRigAssetSoftReference& InRef, bool bForceLoad)
{
	return InRef.LoadStrongReference(bForceLoad);
}

FControlRigAssetStrongReference UControlRigAssetReferenceLibrary::GetStrongReferenceFromAsset(UObject* InAsset)
{
	return FControlRigAssetStrongReference(InAsset);
}

FControlRigAssetSoftReference UControlRigAssetReferenceLibrary::GetSoftReferenceFromStrongReference(const FControlRigAssetStrongReference& InRef)
{
	return FControlRigAssetSoftReference(InRef.Get());
}

bool UControlRigAssetReferenceLibrary::EqualEqual_ControlRigAssetSoftReference(const FControlRigAssetSoftReference& A, const FControlRigAssetSoftReference& B)
{
	return A == B;
}

bool UControlRigAssetReferenceLibrary::NotEqual_ControlRigAssetSoftReference(const FControlRigAssetSoftReference& A, const FControlRigAssetSoftReference& B)
{
	return !(A == B);
}

bool UControlRigAssetReferenceLibrary::EqualEqual_ControlRigAssetStrongReference(const FControlRigAssetStrongReference& A, const FControlRigAssetStrongReference& B)
{
	return A == B;
}

bool UControlRigAssetReferenceLibrary::NotEqual_ControlRigAssetStrongReference(const FControlRigAssetStrongReference& A, const FControlRigAssetStrongReference& B)
{
	return !(A == B);
}

FString UControlRigAssetReferenceLibrary::GetControlRigStrongReferencePathName(const FControlRigAssetStrongReference& InRef)
{
	return InRef.GetPathName();
}

FString UControlRigAssetReferenceLibrary::GetControlRigSoftReferencePathName(const FControlRigAssetSoftReference& InRef)
{
	return InRef.GetPathName();
}

FString UControlRigAssetReferenceLibrary::Conv_ControlRigStrongReferenceToString(const FControlRigAssetStrongReference& InRef)
{
	return InRef.GetPathName();
}

FString UControlRigAssetReferenceLibrary::Conv_ControlRigSoftReferenceToString(const FControlRigAssetSoftReference& InRef)
{
	return InRef.GetPathName();
}
