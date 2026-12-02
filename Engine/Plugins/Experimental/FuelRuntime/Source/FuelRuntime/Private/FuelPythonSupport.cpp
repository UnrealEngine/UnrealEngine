// Copyright Epic Games, Inc. All Rights Reserved.

#include "FuelPythonSupport.h"

#include "Fuel.h"
#include "IPythonScriptPlugin.h"
#include "NativeClassIndex.h"
#include "OnDemandModules.h"

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

// The paths within a /Script package that a type Python calls PythonName may have. A ScriptName, current or
// deprecated, names its type directly, and a type that has one is exposed under nothing else - not its engine name
// nor its redirected old names. Otherwise Python uses the engine name, dropping an enum's E prefix
// (unreal.SpriteCollisionMode for ESpriteCollisionMode) but keeping the C++ prefix of one that starts with a digit
// (unreal.U3DThing for U3DThing), and a core redirect's old name is a deprecated name. Python names a delegate
// signature Foo for FFoo, and flattens one declared in a class into Owner_Foo under the owner's Python name; a
// top-level delegate's own name can contain '_', so every split is a candidate.
static TArray<FString> GetPythonNameObjectPaths(const FString& PythonName)
{
	using namespace UE::Fuel;

	TArray<FString> Paths;
	NativeClassIndex::FindEngineNamesForScriptName(PythonName, Paths);

	auto AddEngineName = [&Paths](const FString& EngineName)
	{
		if (!NativeClassIndex::HasScriptName(EngineName))
		{
			Paths.AddUnique(EngineName);
		}
	};
	AddEngineName(PythonName);
	AddEngineName(TEXT("E") + PythonName);
	if (PythonName.Len() > 1 && FCString::Strchr(TEXT("UAF"), PythonName[0]) && FChar::IsDigit(PythonName[1]))
	{
		AddEngineName(PythonName.Mid(1));
	}

	auto AddRedirected = [&Paths](ECoreRedirectFlags Type, const FString& OldName, const FString& OldOuter)
	{
		// A name nothing has created can't be a redirect's old name, and script names shouldn't grow the name table
		const FName OldFName(*OldName, FNAME_Find);
		const FName OldOuterFName = OldOuter.IsEmpty() ? NAME_None : FName(*OldOuter, FNAME_Find);
		if (OldFName.IsNone() || (!OldOuter.IsEmpty() && OldOuterFName.IsNone()))
		{
			return;
		}
		const FCoreRedirectObjectName OldObjectName(OldFName, OldOuterFName, NAME_None);
		const FCoreRedirectObjectName NewObjectName = FCoreRedirects::GetRedirectedName(Type, OldObjectName, ECoreRedirectMatchFlags::AllowPartialMatch);
		if (NewObjectName.ObjectName == OldObjectName.ObjectName && NewObjectName.OuterName == OldObjectName.OuterName)
		{
			return;
		}
		const FString NewName = NewObjectName.ObjectName.ToString();
		if (NewObjectName.OuterName.IsNone())
		{
			if (!NativeClassIndex::HasScriptName(NewName))
			{
				Paths.AddUnique(NewName);
			}
		}
		else
		{
			Paths.AddUnique(NewObjectName.OuterName.ToString() + TEXT(":") + NewName);
		}
	};
	AddRedirected(ECoreRedirectFlags::Type_Class, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Struct, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Enum, PythonName, FString());
	AddRedirected(ECoreRedirectFlags::Type_Enum, TEXT("E") + PythonName, FString());

	const TCHAR* DelegateSuffix = TEXT("__DelegateSignature");
	Paths.AddUnique(PythonName + DelegateSuffix);
	AddRedirected(ECoreRedirectFlags::Type_Function, PythonName + DelegateSuffix, FString());
	TArray<FString> Owners;
	for (int32 Index = PythonName.Find(TEXT("_"), ESearchCase::CaseSensitive); Index != INDEX_NONE; Index = PythonName.Find(TEXT("_"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Index + 1))
	{
		const FString OwnerPythonName = PythonName.Left(Index);
		const FString Delegate = PythonName.Mid(Index + 1) + DelegateSuffix;
		Owners.Reset();
		NativeClassIndex::FindEngineNamesForScriptName(OwnerPythonName, Owners);
		if (!NativeClassIndex::HasScriptName(OwnerPythonName))
		{
			Owners.AddUnique(OwnerPythonName);
		}
		if (OwnerPythonName.Len() > 1 && FCString::Strchr(TEXT("UA"), OwnerPythonName[0]) && FChar::IsDigit(OwnerPythonName[1]))
		{
			Owners.AddUnique(OwnerPythonName.Mid(1));
		}
		for (const FString& Owner : Owners)
		{
			Paths.AddUnique(Owner + TEXT(":") + Delegate);
			AddRedirected(ECoreRedirectFlags::Type_Function, Delegate, Owner);
		}
	}
	return Paths;
}

// Python asked for unreal.<Name> and the module doesn't have it: find the type it would expose under that name,
// starting the module that defines it if this host never did, and hand it back for Python to wrap.
static const UField* ResolveMissingPythonName(const FString& PythonName)
{
	const TArray<FString> Paths = GetPythonNameObjectPaths(PythonName);

	// The index only lists modules that aren't loaded. Python attribute lookup is case-sensitive, so only an exact
	// match may start a module. Names it has nothing for are remembered (capped) so probes in a loop don't repeat
	// the lookups.
	struct FCaseSensitiveKeyFuncs : DefaultKeyFuncs<FString>
	{
		static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
		static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
	};
	static TSet<FString, FCaseSensitiveKeyFuncs> NamesNotInIndex;
	if (!NamesNotInIndex.Contains(PythonName))
	{
		TArray<FName> Modules;
		for (const FString& Path : Paths)
		{
			UE::Fuel::NativeClassIndex::FindModulesForType(Path, Modules, ESearchCase::CaseSensitive);
		}
		if (Modules.IsEmpty() && NamesNotInIndex.Num() < 4096)
		{
			NamesNotInIndex.Add(PythonName);
		}
		for (FName Module : Modules)
		{
			UE::Fuel::OnDemandModules::StartModule(Module, *(TEXT("Python unreal.") + PythonName));
		}
	}

	// A type can also be registered without its module started, when its DLL is only loaded as another module's
	// import. Returning it unstarted would leave that module's subsystems uncreated.
	TArray<UObject*> Candidates;
	for (const FString& Path : Paths)
	{
		int32 LeafStart = INDEX_NONE;
		Path.FindLastChar(TEXT(':'), LeafStart);
		const FName LeafName(*Path.Mid(LeafStart + 1), FNAME_Find);
		if (LeafName.IsNone())
		{
			continue;
		}

		Candidates.Reset();
		StaticFindAllObjectsFast(Candidates, UField::StaticClass(), LeafName);
		for (UObject* Candidate : Candidates)
		{
			const UPackage* Package = Candidate->GetPackage();
			FNameBuilder PackageName(Package->GetFName());
			if (!FPackageName::IsScriptPackage(PackageName.ToView()) || !Candidate->GetPathName(Package).Equals(Path, ESearchCase::CaseSensitive))
			{
				continue;
			}
			if (UE::Fuel::OnDemandModules::StartModule(FPackageName::GetShortFName(Package->GetFName()), *(TEXT("Python unreal.") + PythonName)))
			{
				return CastChecked<UField>(Candidate);
			}
		}
	}
	return nullptr;
}

// Python looked up an attribute an instance of Type doesn't have: find the function libraries with a ScriptMethod that
// Python would expose on Type or a type it derives from under that name, starting their modules if this host never
// did, and hand them back for Python to wrap. Names no library declares start nothing.
static TArray<const UClass*> ResolveMissingPythonMethod(const UStruct* Type, const FString& PythonName)
{
	using namespace UE::Fuel;

	if (!Type || !NativeClassIndex::HasScriptMethodNamed(PythonName))
	{
		return {};
	}

	TArray<NativeClassIndex::FScriptMethodLibrary> Libraries;
	for (const UStruct* Struct = Type; Struct; Struct = Struct->GetSuperStruct())
	{
		NativeClassIndex::FindScriptMethodLibraries(Struct->GetName(), PythonName, Libraries);
	}
	if (const UClass* Class = Cast<UClass>(Type))
	{
		for (const UClass* ClassWithInterfaces = Class; ClassWithInterfaces; ClassWithInterfaces = ClassWithInterfaces->GetSuperClass())
		{
			for (const FImplementedInterface& Interface : ClassWithInterfaces->Interfaces)
			{
				if (Interface.Class)
				{
					NativeClassIndex::FindScriptMethodLibraries(Interface.Class->GetName(), PythonName, Libraries);
				}
			}
		}
	}

	TArray<const UClass*> LibraryClasses;
	for (const NativeClassIndex::FScriptMethodLibrary& Library : Libraries)
	{
		if (!OnDemandModules::StartModule(Library.Module, *FString::Printf(TEXT("Python %s.%s"), *Type->GetName(), *PythonName)))
		{
			continue;
		}
		const FTopLevelAssetPath ClassPath(FName(*(TEXT("/Script/") + Library.Module.ToString())), FName(*Library.ClassName));
		if (const UClass* LibraryClass = FindObject<UClass>(ClassPath))
		{
			LibraryClasses.AddUnique(LibraryClass);
		}
	}
	return LibraryClasses;
}

void UE::Fuel::PythonSupport::BindResolvers()
{
	IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
	if (Python == nullptr)
	{
		return;
	}

	FOnPythonResolveMissingUnrealName& Resolver = Python->OnResolveMissingUnrealName();
	if (ensureMsgf(!Resolver.IsBound(), TEXT("Another resolver already owns OnResolveMissingUnrealName")))
	{
		Resolver.BindStatic(&ResolveMissingPythonName);
		UE::Fuel::AddShutdownCleanup(TEXT("Python resolver"), []()
		{
			if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
			{
				PythonAtShutdown->OnResolveMissingUnrealName().Unbind();
			}
		});
	}

	FOnPythonResolveMissingUnrealMethod& MethodResolver = Python->OnResolveMissingUnrealMethod();
	if (ensureMsgf(!MethodResolver.IsBound(), TEXT("Another resolver already owns OnResolveMissingUnrealMethod")))
	{
		MethodResolver.BindStatic(&ResolveMissingPythonMethod);
		UE::Fuel::AddShutdownCleanup(TEXT("Python method resolver"), []()
		{
			if (IPythonScriptPlugin* PythonAtShutdown = IPythonScriptPlugin::Get())
			{
				PythonAtShutdown->OnResolveMissingUnrealMethod().Unbind();
			}
		});
	}
}
