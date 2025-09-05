// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStateGeneratedClass.h"
#include "SceneStateTemplateData.h"

#if WITH_EDITOR
#include "StructUtils/UserDefinedStruct.h"
#include "StructUtilsDelegates.h"
#endif

USceneStateGeneratedClass::USceneStateGeneratedClass()
{
	SharedTemplateData.InitializeAs<FSceneStateTemplateData>(TNotNull<const UClass*>(this));

#if WITH_EDITOR
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		OnObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddUObject(this, &USceneStateGeneratedClass::OnObjectsReinstanced);
		OnStructsReinstancedHandle = UE::StructUtils::Delegates::OnUserDefinedStructReinstanced.AddUObject(this, &USceneStateGeneratedClass::OnStructsReinstanced);
	}
#endif
}

FConstSharedStruct USceneStateGeneratedClass::GetSharedTemplateData() const
{
	return SharedTemplateData;
}

void USceneStateGeneratedClass::Link(FArchive& Ar, bool bInRelinkExistingProperties)
{
	Super::Link(Ar, bInRelinkExistingProperties);
	if (IsFullClass())
	{
		GetTemplateData().Link();
	}
}

void USceneStateGeneratedClass::PurgeClass(bool bInRecompilingOnLoad)
{
	Super::PurgeClass(bInRecompilingOnLoad);
	GetTemplateData().Reset();
}

void USceneStateGeneratedClass::PostLoad()
{
	Super::PostLoad();
	ResolveBindings();
}

void USceneStateGeneratedClass::BeginDestroy()
{
	Super::BeginDestroy();
	GetTemplateData().Reset();
	SharedTemplateData.Reset();
}

FSceneStateTemplateData& USceneStateGeneratedClass::GetTemplateData()
{
	return SharedTemplateData.Get<FSceneStateTemplateData>();
}

void USceneStateGeneratedClass::ResolveBindings()
{
	if (IsFullClass())
	{
		GetTemplateData().ResolveBindings();
	}
}

bool USceneStateGeneratedClass::IsFullClass() const
{
#if WITH_EDITOR
	FNameBuilder ClassName(GetFName());
	FStringView ClassNameView = ClassName.ToView();
	return !ClassNameView.StartsWith(TEXT("SKEL_")) && !ClassNameView.StartsWith(TEXT("REINST_"));
#else
	return true;
#endif
}

#if WITH_EDITOR
void USceneStateGeneratedClass::OnObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	if (IsFullClass())
	{
		GetTemplateData().OnObjectsReinstanced(InReplacementMap);
	}
}

void USceneStateGeneratedClass::OnStructsReinstanced(const UUserDefinedStruct& InStruct)
{
	if (IsFullClass())
	{
		GetTemplateData().OnStructsReinstanced(InStruct);
	}
}
#endif
