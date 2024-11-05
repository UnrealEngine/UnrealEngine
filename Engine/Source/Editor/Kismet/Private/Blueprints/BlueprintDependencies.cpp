// Copyright Epic Games, Inc. All Rights Reserved.

#include "Blueprints/BlueprintDependencies.h"

#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/ScopeExit.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryWriter.h"
#include "JsonObjectGraph/Stringify.h"

/*
	BLUEPRINT DEPENDENCIES DESIGN

	This file is meant to capture external dependencies of a blueprint so that it can
	be reliably recooked when its inputs change. It currently has only been tested
	against data only blueprints, which represente default value changes made against
	some parent class. This means that any time the parent class(es) change the blueprint
	must be recooked. Because there is not an obvious artifact to identify for native
	classes any native classes are serialized to json for the purpose of providing identity.

	This captures, among other things, the class default values and custom versions used
	in that native class(es) serialization routines. Non-native classes are checked for
	identity using a blake3 hash of their source artifact. Both of these approaches have
	drawbacks, and as these drawbacks are addressed I will look towards unifying native
	or blueprint class dependencies.

	We also want to extend this design to blueprints with bytecode, functions, extensions,
	etc.
*/

namespace UE::Private
{
constexpr int32 BlueprintCookDependenciesVersion = 1;

static bool IsNativeObject( const UObject* Obj);
static FString HashClass(const UClass* Class);
static FString HashNativeClass( const UClass* NativeClass);
static FString HashPackage( const UPackage* Package );
static FString HashFile(const FString& Filename);
static bool ReadBytesFromFile(const TCHAR* Filename, TArray64<uint8>& OutBytes);

static void NotCacheable(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context);
static void ValidateBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context);
static void GenerateBlueprintDependencies(const UBlueprint* ForBP, FBlueprintDependencies& OutDependencies);
static bool LoadBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context, FBlueprintDependencies& OutDependencies);
static void SaveBPCookDepenenciesImpl(FCbWriter& Writer, const FBlueprintDependencies& Dependencies);
}

static bool UE::Private::IsNativeObject( const UObject* Obj)
{
	return Obj->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn);
}

static FString UE::Private::HashClass(const UClass* Class)
{
	// for native classes we have no artifact to hash so hash the class itself,
	// for non-native classes just hash the artifact (.uasset, aka package):
	if(Class->HasAnyClassFlags(CLASS_Native))
	{
		return HashNativeClass(Class);
	}
	else
	{
		return HashPackage(Class->GetPackage());
	}
}

static FString UE::Private::HashNativeClass( const UClass* NativeClass)
{
	// We're using UE::JsonObjectGraph because it is robust compared to ExportText and 
	// the other core level facilities. Exporting a class to text using ExportText has
	// always produced an empty object, which is not meaningful. JsonObjectGraph::Stringify
	// will provide identity for the UClass:
	FUtf8String StringifiedClass = UE::JsonObjectGraph::Stringify(
		{NativeClass, NativeClass->ClassDefaultObject}, 
		FJsonStringifyOptions(EJsonStringifyFlags::FilterEditorOnlyData));
	FBlake3 Hash;
	Hash.Update(StringifiedClass.GetCharArray().GetData(), StringifiedClass.GetCharArray().Num());
	return LexToString(Hash.Finalize());
}

static FString UE::Private::HashPackage(const UPackage* Package)
{
	const FName ParentPackageName = Package->GetFName();
	// we don't want to have to load the asset so hash its file rather than the class itself:
	FString Result;
	const bool bSuceeded = FPackageName::TryConvertLongPackageNameToFilename(
		ParentPackageName.ToString(), Result, FPackageName::GetAssetPackageExtension());
	if(bSuceeded)
	{
		return UE::Private::HashFile(Result);
	}
	return FString();
}

static FString UE::Private::HashFile(const FString& Filename)
{
	TArray64<uint8> FileData;
	if(!ReadBytesFromFile(*Filename, FileData))
	{
		return FString();
	}

	FBlake3 Hash;
	Hash.Update(FileData.GetData(), FileData.Num());

	return LexToString(Hash.Finalize());
}

static bool UE::Private::ReadBytesFromFile(const TCHAR* Filename, TArray64<uint8>& OutBytes)
{
	OutBytes.Reset();
	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileReader(Filename));
	if(FileArchive == TUniquePtr<FArchive>())
	{
		return false;
	}
	
	const int64 TotalSize = FileArchive->TotalSize();
	if(TotalSize <= 0)
	{
		return false;
	}
	
	OutBytes.AddUninitialized(TotalSize);
	FileArchive->Serialize(OutBytes.GetData(), TotalSize);
	return true;
}

void UE::Private::NotCacheable(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{	
	Context.LogInvalidated(
		TEXT("Package is not yet cacheable"));
}
UE_COOK_DEPENDENCY_FUNCTION(NotCacheable, UE::Private::NotCacheable);

// BEGIN PAIR VALIDATE/GENERATE
void UE::Private::ValidateBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context)
{
	// MUST MATCH UE::Private::GenerateBlueprintDependencies
	FBlueprintDependencies Dependencies;
	if(!LoadBPCookDependenciesImpl(Args, Context, Dependencies))
	{
		return;
	}

	// confirm dependencies do/do not match the artifact - must correspond to 
	for(const FInheritanceDependency& InheritanceDependency : Dependencies.InheritanceChain)
	{
		// if the dependency is native hash the native class and confirm it matches:
		const FName NativeClassName = InheritanceDependency.NativeClassName;
		const FName PackageName = InheritanceDependency.PackageName;
		if( NativeClassName != FName())
		{
			const UPackage* Package = FindObjectFast<UPackage>(nullptr, PackageName);
			if(!Package)
			{
				Context.LogInvalidated(
					FString::Printf(TEXT("Native Package Missing: %s"), *PackageName.ToString()));
				return;
			}
			const UClass* Class = FindObjectFast<UClass>(
				const_cast<UPackage*>(Package), NativeClassName);
			if(!Class)
			{
				Context.LogInvalidated(
					FString::Printf(TEXT("Native Class Missing: %s"), *NativeClassName.ToString()));
				return;
			}
			if(InheritanceDependency.Hash != UE::Private::HashClass(Class))
			{
				Context.LogInvalidated(FString::Printf(TEXT("Native Class Changed: %s"), *Class->GetPathName()));
				return;
			}
		}
		// else if the dependency is from a package hash that package and confirm it matches:
		else
		{
			FString PackageFilename;
			const bool bSuceeded = FPackageName::TryConvertLongPackageNameToFilename(
				PackageName.ToString(), PackageFilename,  FPackageName::GetAssetPackageExtension());
			check(bSuceeded);
			if(InheritanceDependency.Hash != UE::Private::HashFile(PackageFilename))
			{
				Context.LogInvalidated(FString::Printf(TEXT("Package Changed: %s"), *PackageFilename));
				return;
			}
		}
	}
}
UE_COOK_DEPENDENCY_FUNCTION(ValidateBPCookDependenciesImpl, UE::Private::ValidateBPCookDependenciesImpl);

void UE::Private::GenerateBlueprintDependencies(const UBlueprint* ForBP, FBlueprintDependencies& OutDependencies)
{
	// MUST MATCH UE::Private::ValidateBPCookDependenciesImpl
	const UClass* Hierarchy = ForBP->GeneratedClass;
	while(Hierarchy)
	{
		FInheritanceDependency Dependency = {
			.PackageName = Hierarchy->GetPackage()->GetFName(),
			// class native branch sets NativeClassName, which controls class hashing 
			// behavior here and above in ValidateBPCookDependenciesImpl
			.NativeClassName = Hierarchy->HasAnyClassFlags(CLASS_Native) ? Hierarchy->GetFName() : FName(),
			.Hash = UE::Private::HashClass(Hierarchy)
		};
		OutDependencies.InheritanceChain.Emplace(
			MoveTemp(Dependency)
		);
		Hierarchy = Hierarchy->GetSuperClass();
	}
}
// END PAIR VALIDATE/GENERATE

// BEGIN PAIR LOAD/SAVE
bool UE::Private::LoadBPCookDependenciesImpl(FCbFieldViewIterator Args, UE::Cook::FCookDependencyContext& Context, FBlueprintDependencies& OutDependencies)
{
	// MUST MATCH UE::Private::SaveBPCookDepenenciesImpl:
	FCbFieldViewIterator ArgField(Args);
	const int32 ArgsVersion = (ArgField++).AsInt32(); // Writer << BlueprintCookDependenciesVersion;
	if (ArgsVersion != BlueprintCookDependenciesVersion)
	{
		Context.LogInvalidated(TEXT("Blueprint Cook Dependency Version Changed"));
		return false;
	}
	
	FUtf8StringView DependencyData = (ArgField++).AsString(); // Writer << DependenciesSerialized;
	FString AsFString(DependencyData);
	FStringOutputDevice Errors;
	FBlueprintDependencies::StaticStruct()->ImportText(
		*AsFString, &OutDependencies, nullptr, 0, &Errors, []() {return FString(); });
	if (!Errors.IsEmpty())
	{
		Context.LogError(FString::Printf(TEXT("Could not load Blueprint dependencies: %s"), *Errors));
		return false;
	}

	return true;
}

void UE::Private::SaveBPCookDepenenciesImpl(FCbWriter& Writer, const FBlueprintDependencies& Dependencies)
{
	// MUST MATCH UE::Private::LoadBPCookDependenciesImpl
	FString DependenciesSerialized;
	FBlueprintDependencies::StaticStruct()->ExportText(
		DependenciesSerialized, &Dependencies, nullptr, nullptr, 0, nullptr);

	Writer << BlueprintCookDependenciesVersion;
	Writer << DependenciesSerialized;
}
// END PAIR LOAD/SAVE

UE::Cook::FCookDependency UE::Private::BlueprintDependencies::RecordCookDependencies(const UBlueprint* BP)
{
	if(!BP->ParentClass || 
		!BP->GeneratedClass ||
		!BP->GeneratedClass->IsChildOf(UObject::StaticClass()) ||
		!FBlueprintEditorUtils::IsDataOnlyBlueprint(BP) )
	{
		// These BPs cannot yet be cached:
		return UE::Cook::FCookDependency::Function(
			UE_COOK_DEPENDENCY_FUNCTION_CALL(NotCacheable), FCbFieldIterator());
	}

	FBlueprintDependencies Deps;
	UE::Private::GenerateBlueprintDependencies(BP, Deps);

	FCbWriter Writer;
	UE::Private::SaveBPCookDepenenciesImpl(Writer, Deps);

	return UE::Cook::FCookDependency::Function(
		UE_COOK_DEPENDENCY_FUNCTION_CALL(ValidateBPCookDependenciesImpl), Writer.Save());
}
