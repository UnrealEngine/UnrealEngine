// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/ModuleQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"

// 1 - initial version
static constexpr uint32 GProjectModulesQueryVersion = 1;

// 1 - initial version
static constexpr uint32 GModulePartsQueryVersion = 1;

static void RegisterModuleQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&ProjectModulesQuery, "ProjectModulesQuery")
		.AddVersion(GProjectModulesQueryVersion);

	Session.RegisterQuery(&ModulePartsQuery, "ModulePartsQuery")
		.AddVersion(GModulePartsQueryVersion);
}
static const FQueryRegistrar GModuleQueriesRegistrar(&RegisterModuleQueries);

// Index of the first element whose Member is not less than Value. Algo::LowerBound is ambiguous on uLang types.
template <typename TElement, typename TValue>
static int32 LowerBound(const TArray<TElement>& Elements, const TValue& Value, TValue TElement::* Member)
{
	int32 Begin = 0;
	int32 End = Elements.Num();
	while (Begin < End)
	{
		const int32 Middle = (Begin + End) / 2;
		if (Elements[Middle].*Member < Value)
		{
			Begin = Middle + 1;
		}
		else
		{
			End = Middle;
		}
	}
	return Begin;
}

static FModuleParts& FindOrAddModule(TArray<FModuleParts>& Modules, const uLang::CUTF8String& Path)
{
	const int32 Index = LowerBound(Modules, Path, &FModuleParts::Path);
	if (!Modules.IsValidIndex(Index) || !(Modules[Index].Path == Path))
	{
		Modules.InsertDefaulted(Index);
		Modules[Index].Path = Path;
	}
	return Modules[Index];
}

static void AddModuleTree(TArray<FModuleParts>& Modules, const uLang::CUTF8String& Path, const TQueryHandle<FDesugaredPackage>& Package, const TQueryHandle<FDesugaredModule>& ModuleHandle)
{
	FindOrAddModule(Modules, Path).Parts.Add(FModulePart{Package, ModuleHandle});
	if (ModuleHandle.IsNullOrEmpty())
	{
		return;
	}

	for (const TQueryHandle<FDesugaredModule>& Submodule : ModuleHandle.Get()->Submodules)
	{
		const uLang::CUTF8String& Name = Submodule.Get()->Name;

		// Found again each time, as the recursion below adds modules
		TArray<uLang::CUTF8String>& Names = FindOrAddModule(Modules, Path).Submodules;
		int32 NameIndex = 0;
		while (NameIndex < Names.Num() && Names[NameIndex] < Name)
		{
			++NameIndex;
		}
		if (!Names.IsValidIndex(NameIndex) || !(Names[NameIndex] == Name))
		{
			Names.Insert(Name, NameIndex);
		}

		uLang::CUTF8StringBuilder SubmodulePath;
		SubmodulePath.Append(Path);
		SubmodulePath.Append("/");
		SubmodulePath.Append(Name);
		AddModuleTree(Modules, SubmodulePath.MoveToString(), Package, Submodule);
	}
}

void ProjectModulesQuery(IQueryContext& Context, TOutputHandle<FProjectModules> OutHandle, TQueryHandle<FDesugaredProject> Project)
{
	FProjectModules Result;

	for (const TQueryHandle<FCompilationUnit>& Unit : Project.Get()->CompilationUnits)
	{
		for (const FCompilationUnitPackage& UnitPackage : Unit.Get()->Packages)
		{
			const FDesugaredPackage* Package = UnitPackage.Package.Get();
			AddModuleTree(Result.Modules, Package->Settings.Get()->Settings._VersePath, UnitPackage.Package, Package->RootModule);
		}
	}

	OutHandle.Finalize(MoveTemp(Result));
}

void ModulePartsQuery(IQueryContext& Context, TOutputHandle<FModuleParts> OutHandle, TQueryHandle<FDesugaredProject> Project, uLang::CUTF8String Path)
{
	const TArray<FModuleParts>& Modules = Context.Execute(ProjectModulesQuery, Project).Get()->Modules;

	const int32 Index = LowerBound(Modules, Path, &FModuleParts::Path);
	if (Modules.IsValidIndex(Index) && Modules[Index].Path == Path)
	{
		OutHandle.Finalize(FModuleParts(Modules[Index]));
		return;
	}

	FModuleParts None;
	None.Path = MoveTemp(Path);
	OutHandle.Finalize(MoveTemp(None));
}
