// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_COMPILER

#include "SolarisIde.h"

#include "AutoRTFM/Defines.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreGlobals.h"
#include "UObject/Package.h"
#include "UObject/NameTypes.h" // for GetTypeHash(FName)
#include "UObject/UObjectGlobals.h" // for NewObject<>
#include "UObject/UObjectHash.h" // for GetObjectsWithOuter()
#include "SolPImplUtils.h"
#include "ISolarisModule.h"
#include "SolarisBpVmAssembler.h"
#include "SolarisCVars.h"
#include "SolIdeSourceProject.h"
#include "SolIdeDataSource.h"
#include "uLang/SourceProject/SourceDataProject.h" // for CSourceDataPackage
#include "SolarisRuntime.h"
#include "HAL/FileManager.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "SolBuildDiagnostic_Internal.h" // for MakeSolDiagnosticFromGlitch()
#include "VerseAssetReflection.h"
#include "VerseExportMetadataInjection.h"
#include "VersePathInjection.h"
#include "Verse/VersePathRegistry.h"
#include "Verse/VerseUObjectBinding.h"
#include "VerseVM/VVMCVars.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMVerseClass.h"

#include "uLang/Common/Algo/Cases.h"
#include "uLang/CompilerPasses/ApiLayerInjections.h" // for IPostSemAnalysisInjection
#include "Misc/PackageName.h" // for FPackageName::TryConvertLongPackageNameToFilename
#include "uLang/Semantics/Expression.h" // for CastPackage
#include "uLang/Semantics/SemanticScope.h" // for CLogicalScope
#include "uLang/SourceProject/PackageRole.h" // for EPackageRole
#include "uLang/Syntax/VstNode.h" // for GetSnippetPath, Whence
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/Semantics/DeprecatedUsageTelemetryInjection.h"
#include "uLang/Semantics/TypeAlias.h"
#include "uLang/Toolchain/ModularFeatureManager.h" // for TModularFeatureRegHandle<>
#include "uLangVplModule.h"
#include "HAL/IConsoleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogSolarisIde, Log, All);

#ifndef WITH_VERSE_TEST
#define WITH_VERSE_TEST 0
#endif

LLM_DEFINE_TAG(SolarisIde_AssetUsage);
/* SolarisIde_Impl

 *****************************************************************************/

namespace SolarisIde_Impl
{
	// The Content Worker will pass as a command-line argument the version where this island was last uploaded.
	// This is expected to follow the Fortnite release convention. For example, `28.20` would be `2820`.
	static int32_t VerseUploadedAtFNVersion = VerseFN::UploadedAtFNVersion::Latest;
	static FAutoConsoleVariableRef CVarVerseValidationEpochOverride(
		TEXT("Verse.UploadedAtFNVersion"),
		VerseUploadedAtFNVersion,
		TEXT(""));

	// The release this build is running as, same convention as Verse.UploadedAtFNVersion.
	static int32_t VerseCurrentFNVersion = VerseFN::UploadedAtFNVersion::Latest;
	static FAutoConsoleVariableRef CVarVerseCurrentFNVersion(
		TEXT("Verse.CurrentFNVersion"),
		VerseCurrentFNVersion,
		TEXT(""));

	AUTORTFM_DISABLE static FORCEINLINE uLang::TSRef<uLang::CSemanticProgram> MakeNewProgram()
	{
		uLang::TSRef<uLang::CSemanticProgram> NewProgram = uLang::TSRef<uLang::CSemanticProgram>::New();
		NewProgram->Initialize();
		NewProgram->PopulateCoreAPI();

		return NewProgram;
	}

	static bool bProcessSuperclassForAssetDependency = true;
	static FAutoConsoleVariableRef CVarProcessSuperclassForAssetDependency(
		TEXT("Verse.ProcessSuperclassForAssetDependency"),
		bProcessSuperclassForAssetDependency,
		TEXT(""));
}

/* FAssetUsageVisitor
 *****************************************************************************/

struct AUTORTFM_DISABLE FAssetUsageVisitor : public uLang::SAstVisitor
{
	virtual ~FAssetUsageVisitor() = default;
	explicit FAssetUsageVisitor(const uLang::TSRef<uLang::CSemanticProgram>& InSemanticProgram, TMap<uLang::CUTF8String, FVersePathAssetPathMap>& InPackageToUsedAssets, TMap<uLang::CUTF8String, FVersePathDepsMap>& InPackageToDepsGraph, TMap<uLang::CUTF8String, FVersePathPreloadPathMap>& InPackageToPreloadAssets, TMap<uLang::CUTF8String, FVersePathPreloadObjectPathMap>& InPackageToPreloadObjectPaths, TMap<uLang::CUTF8String, TSet<FPrimaryAssetId>>& PackageToPreloadDependencies, FVersePathPreloadPathMap& InPreloadAssetList);

	//~ Begin SAstVisitor interface
	virtual void Visit(const char* FieldName, uLang::CAstNode& AstNode) override
	{
		VisitElement(AstNode);
	}
	virtual void VisitElement(uLang::CAstNode& AstNode) override;
	//~ End SAstVisitor interface

	void VisitPackage(const uLang::CAstPackage* Package, const bool bIsUserPackage)
	{
		// During boot, we may be compiling while the AR is scanning causing contention, so pause that processing temporarily
		IAssetRegistry::FPauseBackgroundProcessingScope PauseBackgroundProcessingScope;

		CurrentPackage = Package;
		bProcessingUserPackages = bIsUserPackage;
		if (Package->_RootModule && Package->_RootModule->GetAstPackage())
		{
			Package->_RootModule->GetAstPackage()->VisitChildren(*this);
		}

		// If we found any circular refs, we now add in all assets from the circular definition into all its dependencies
		for (const TPair<FPackageVersePath, TSet<FPackageVersePath>>& Pair : CircularDefinitions)
		{
			if (const FVersePathAssetPathMap* CircularRefPackageAssetPathMap = PackageToUsedAssets.Find(Pair.Key.PackageName))
			{
				if (const TSet<FName>* CircularRefAssets = CircularRefPackageAssetPathMap->Find(Pair.Key.VersePath))
				{
					const TSet<FName> LocalCircularRefAssets = *CircularRefAssets;

					for (const FPackageVersePath& Dependency : Pair.Value)
					{
						FVersePathAssetPathMap& DependencyPackageAssetPathMap = PackageToUsedAssets.FindOrAdd(Dependency.PackageName);
						TSet<FName>& DependencyPackageAssets = DependencyPackageAssetPathMap.FindOrAdd(Dependency.VersePath);
						DependencyPackageAssets.Append(LocalCircularRefAssets);

						// These assets are inherited from the cycle origin, NOT direct references of this
						// dependent definition -- the cycle back-edge is not modelled as a DefinitionEdge. Record them in
						// the dedicated CircularAssets bucket rather than polluting DirectAssets; the graph walk folds
						// CircularAssets into the closure, so cyclic definitions still reproduce the flattened set.
						FVersePathDeps& DependencyDepsNode = PackageToDepsGraph.FindOrAdd(Dependency.PackageName).FindOrAdd(Dependency.VersePath);
						DependencyDepsNode.CircularAssets.Append(LocalCircularRefAssets);
					}
				}
			}
		}
		CircularDefinitions.Reset();
	}

	void ProcessClassDefinition(const uLang::CClass& ClassDefinition);
	void ProcessInvocation(const uLang::CExprInvocation& Invocation);
	void ProcessDataDefinition(const uLang::CDataDefinition& DataDefinition);
	void ProcessTypeAlias(const uLang::CTypeAlias& TypeAlias);
	void AddUsedAsset(const uLang::CUTF8String& AssetPathString);
	// Records the asset package /<MountPoint>/<PackageRelativePath> as a used asset if the asset registry holds a redirector there.
	bool TryAddRedirectorAsset(const uLang::CAstPackage& AliasPackage, const uLang::CUTF8String& PackageRelativePath);

	bool TryPushNewDefinition(const uLang::CUTF8String& PackageName, const uLang::CUTF8StringBuilder& VersePath, const uLang::CAstNode& AstNode)
	{
		// TODO: (yiliang.siew) This relies on the asset-reflection specific implementation details and should be revised
		// to work through transitive function calls.
		bool bExportAssets = bProcessingUserPackages || AstNode.GetNodeType() != uLang::EAstNodeType::Definition_Function;
		if (const FVersePathAssetPathMap* VersePathAssetPathMap = PackageToUsedAssets.Find(PackageName))
		{
			if (VersePathAssetPathMap->Contains(VersePath.AsCString()))
			{
				// If we should export assets and we are referring to a definition we know has assets 
				// then track that we need to accumulate those assets when we later pop our definition
				// from the processing stack. This avoid needing to push all the assets from the definition
				// into the AssetStack which could be quite large.
				if (bExportAssets && !DefinitionStack.IsEmpty())
				{
					FPackageVersePath& PackageVersePath = DefinitionStack.Top();
					TPair<uLang::CUTF8String, uLang::CUTF8String> Pair { PackageName, VersePath };
					const uint32 Hash = GetTypeHash(Pair);
					if (!PackageVersePath.PackageVersePathAssetsToImport.ContainsByHash(Hash, Pair))
					{
						PackageVersePath.PackageVersePathAssetsToImport.AddByHash(Hash, Pair);
					}
				}
				return false;
			}
		}

		if (VisitedNodes.Contains(&AstNode))
		{
			// Are we currently processing this node? If so we might have a circular ref
			if (ProcessingNodes.Contains(&AstNode))
			{
				if (!DefinitionStack.IsEmpty())
				{
					// For circular references, record which definition has a circular reference
					// and trace back all definitions until the circular reference. Those nodes will be updated
					// after visiting to inheriting all assets from the originating circular reference.
					TSet<FPackageVersePath> NodesToUpdate;
					int32 Index = DefinitionStack.Num();
					do
					{
						FPackageVersePath& PackageVersePath = DefinitionStack[--Index];
						if (PackageVersePath.Node == &AstNode)
						{
							break;
						}
						NodesToUpdate.Add(PackageVersePath);
					} while (Index);

					if (!NodesToUpdate.IsEmpty())
					{
						CircularDefinitions.FindOrAdd({ VersePath.AsCString(), PackageName}).Append(MoveTemp(NodesToUpdate));
					}
				}
			}
			return false;
		}
		VisitedNodes.Add(&AstNode);
		ProcessingNodes.Add(&AstNode);

		FPackageVersePath& PackageVersePath = DefinitionStack.AddDefaulted_GetRef();
		PackageVersePath.PackageName = PackageName;
		PackageVersePath.VersePath = VersePath.AsCString();
		PackageVersePath.AssetStartIndex = AssetStack.Num();
		PackageVersePath.Node = &AstNode;
		PackageVersePath.bExportAssets = bExportAssets;

		return true;
	}

	void CheckForPreloadReference(const uLang::CUTF8String& PackageName, const uLang::CUTF8StringBuilder& VersePath)
	{
		if (TSet<FPrimaryAssetId>* Ids = PreloadAssetList.Find(VersePath.AsCString()))
		{
			TSet<FPrimaryAssetId>& PreloadDependenciesForPackage = PackageToPreloadAssetDependencies.FindOrAdd(PackageName);
			PreloadDependenciesForPackage.Append(*Ids);
		}
	}

private:
	struct FPackageVersePath
	{
		uLang::CUTF8String VersePath;
		uLang::CUTF8String PackageName;
		const uLang::CAstNode* Node;
		TSet<TPair<uLang::CUTF8String, uLang::CUTF8String>> PackageVersePathAssetsToImport;
		int32 AssetStartIndex;
		// Should ancestor definitions inherit the assets for this definition
		// (e.g. typically functions should be self-contained)
		bool bExportAssets = true;

		[[nodiscard]] FORCEINLINE bool UEOpEquals(const FPackageVersePath& Other) const
		{
			return VersePath == Other.VersePath && PackageName == Other.PackageName;
		}
		[[nodiscard]] AUTORTFM_OPEN friend FORCEINLINE uint32 GetTypeHash(FPackageVersePath PackageVersePath)
		{ 
			return HashCombine(GetTypeHash(PackageVersePath.PackageName), GetTypeHash(PackageVersePath.VersePath));
		}
	};

	const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram;
	const uLang::CClass* LinkerImportAttrClass;
	const uLang::CClass* PreloadAttrClass;
	const uLang::CClass* DeprecatedAttrClass;

	// Track the current package we're visiting
	const uLang::CAstPackage* CurrentPackage = nullptr;

	// Track nodes and definitions we've visited so we can early out
	TSet<const uLang::CAstNode*> VisitedNodes;
	// Track definition nodes we have visited but haven't finished adding the package versepath to PackageToUsedAssets yet
	TSet<const uLang::CAstNode*> ProcessingNodes;
	// Map of package verse paths that have circular references, and the dependent package verse paths that need to be updated
	// to inherit all asset references from the originating circular references
	TMap<FPackageVersePath, TSet<FPackageVersePath>> CircularDefinitions;

	// The list of assets seen while visiting definitions
	TArray<FName> AssetStack;
	// The list of package verse paths for definitions seen while visiting
	TArray<FPackageVersePath> DefinitionStack;
	// The list of preload scope paths in definitions seen while visiting
	TArray<uLang::CUTF8String> PreloadScopePathStack;
	// AssetInjection owned map of all package verse paths + their used asset references per package
	TMap<uLang::CUTF8String, FVersePathAssetPathMap>& PackageToUsedAssets;
	// AssetInjection owned additive DAG: per package, per definition, its DIRECT deps (assets + edges)
	TMap<uLang::CUTF8String, FVersePathDepsMap>& PackageToDepsGraph;
	// AssetInjection owned map of all assets available for preload per package
	TMap<uLang::CUTF8String, FVersePathPreloadPathMap>& PackageToPreloadAssets;
	// AssetInjection owned map of the object paths behind PackageToPreloadAssets, including unresolved ones
	TMap<uLang::CUTF8String, FVersePathPreloadObjectPathMap>& PackageToPreloadObjectPaths;
	// AssetInjection owned map of all assets needing preload per package
	TMap<uLang::CUTF8String, TSet<FPrimaryAssetId>>& PackageToPreloadAssetDependencies;
	// AssetInjection owned map of all assets that globally qualify for preload, including cooked packages.
	FVersePathPreloadPathMap& PreloadAssetList;
	// Used as scratch space for verse paths while visiting
	uLang::CUTF8StringBuilder VersePathBuilder;
	// Controls if we should always inherit all seen assets across definitions or not (affects how we visit function definitions)
	bool bProcessingUserPackages = false;
};

FAssetUsageVisitor::FAssetUsageVisitor(const uLang::TSRef<uLang::CSemanticProgram>& InSemanticProgram, TMap<uLang::CUTF8String, FVersePathAssetPathMap>& InPackageToUsedAssets, TMap<uLang::CUTF8String, FVersePathDepsMap>& InPackageToDepsGraph, TMap<uLang::CUTF8String, FVersePathPreloadPathMap>& InPackageToPreloadAssets, TMap<uLang::CUTF8String, FVersePathPreloadObjectPathMap>& InPackageToPreloadObjectPaths, TMap<uLang::CUTF8String, TSet<FPrimaryAssetId>>& InPackageToPreloadDependencies, FVersePathPreloadPathMap& InPreloadAssetList)
	: SemanticProgram(InSemanticProgram)
	, PackageToUsedAssets(InPackageToUsedAssets)
	, PackageToDepsGraph(InPackageToDepsGraph)
	, PackageToPreloadAssets(InPackageToPreloadAssets)
	, PackageToPreloadObjectPaths(InPackageToPreloadObjectPaths)
	, PackageToPreloadAssetDependencies(InPackageToPreloadDependencies)
	, PreloadAssetList(InPreloadAssetList)
{
	LinkerImportAttrClass = SemanticProgram->_import_as_attribute.Get();
	PreloadAttrClass = SemanticProgram->_preload.Get();
	DeprecatedAttrClass = SemanticProgram->_deprecatedClass;
}

void FAssetUsageVisitor::VisitElement(uLang::CAstNode& AstNode)
{
	bool bProcessingDefinition = false;
	const uLang::EAstNodeType NodeType = AstNode.GetNodeType();
	switch (NodeType)
	{
		case uLang::EAstNodeType::Invoke_Invocation:
		{
			if (VisitedNodes.Contains(&AstNode))
			{
				// If we have already seen this invocation, no need to process definitions or visit children just return
				return;
			}
			VisitedNodes.Add(&AstNode);

			const uLang::CExprInvocation& InvocationExpr = static_cast<const uLang::CExprInvocation&>(AstNode);
			ProcessInvocation(InvocationExpr);
			break;
		}
		case uLang::EAstNodeType::Definition_Function:
		{
			const uLang::CExprFunctionDefinition& ExprFunctionDefinition = static_cast<const uLang::CExprFunctionDefinition&>(AstNode);
			if (ExprFunctionDefinition._Function)
			{
				const uLang::CFunction& Function = *ExprFunctionDefinition._Function;
				const uLang::CAstPackage* Package = Function._EnclosingScope.GetPackage();
				const uLang::CUTF8String& PackageName = Package->_Name;
				Function.GetScopePath(VersePathBuilder);
				if (TryPushNewDefinition(PackageName, VersePathBuilder, AstNode))
				{
					bProcessingDefinition = true;
				}
			}
			break;
		}
		case uLang::EAstNodeType::Identifier_Function:
		{
			const uLang::CExprIdentifierFunction& ExprFunctionDefinition = static_cast<const uLang::CExprIdentifierFunction&>(AstNode);
			const uLang::CFunction& Function = ExprFunctionDefinition._Function;
			if (uLang::CAstNode* FunctionDefinitionNode = Function.GetAstNode())
			{
				const uLang::CAstPackage* Package = Function._EnclosingScope.GetPackage();
				const uLang::CUTF8String& PackageName = Package->_Name;
				Function.GetScopePath(VersePathBuilder);
				if (TryPushNewDefinition(PackageName, VersePathBuilder, *FunctionDefinitionNode))
				{
					bProcessingDefinition = true;
					VisitElement(*FunctionDefinitionNode);
				}
			}
			break;
		}
		case uLang::EAstNodeType::Definition_Data:
		{
			const uLang::CExprDataDefinition& ExprDataDefinition = static_cast<const uLang::CExprDataDefinition&>(AstNode);
			if (ExprDataDefinition._DataMember)
			{
				const uLang::CDataDefinition& DataDefinition = *ExprDataDefinition._DataMember;
				if (const uLang::CAstNode* DataDefinitionNode = DataDefinition.GetAstNode())
				{
					const uLang::CAstPackage* Package = DataDefinition._EnclosingScope.GetPackage();
					const uLang::CUTF8String& PackageName = Package->_Name;
					DataDefinition.GetScopePath(VersePathBuilder);
					if (TryPushNewDefinition(PackageName, VersePathBuilder, *DataDefinitionNode))
					{
						bProcessingDefinition = true;
						ProcessDataDefinition(DataDefinition);
					}
				}
			}
			break;
		}
		case uLang::EAstNodeType::Identifier_Data:
		{
			const uLang::CExprIdentifierData& ExprIdentifierData = static_cast<const uLang::CExprIdentifierData&>(AstNode);
			const uLang::CDataDefinition& DataDefinition = ExprIdentifierData._DataDefinition;

			if (uLang::CAstNode* DataDefinitionNode = DataDefinition.GetAstNode())
			{
				const uLang::CAstPackage* Package = DataDefinition._EnclosingScope.GetPackage();
				const uLang::CUTF8String& PackageName = Package->_Name;
				DataDefinition.GetScopePath(VersePathBuilder);
				if (TryPushNewDefinition(PackageName, VersePathBuilder, *DataDefinitionNode))
				{
					bProcessingDefinition = true;
					VisitElement(*DataDefinitionNode);
				}
			}
			break;
		}
		case uLang::EAstNodeType::Definition_Class:
		{
			const uLang::CExprClassDefinition& ExprClassDefinition = static_cast<const uLang::CExprClassDefinition&>(AstNode);
			if (ExprClassDefinition._Class.Definition())
			{
				const uLang::CClass& ClassDefinition = *static_cast<const uLang::CClass*>(ExprClassDefinition._Class.Definition());
				if (const uLang::CAstNode* ClassDefinitionNode = ClassDefinition.GetAstNode())
				{
					const uLang::CAstPackage* Package = ClassDefinition._EnclosingScope.GetPackage();
					const uLang::CUTF8String& PackageName = Package->_Name;
					ClassDefinition.GetScopePath(VersePathBuilder);
					if (TryPushNewDefinition(PackageName, VersePathBuilder, *ClassDefinitionNode))
					{
						bProcessingDefinition = true;
						ProcessClassDefinition(ClassDefinition);
					}
				}
			}
			break;
		}
		case uLang::EAstNodeType::Identifier_Class:
		{
			const uLang::CExprIdentifierClass& ClassIdentifier = static_cast<const uLang::CExprIdentifierClass&>(AstNode);

			if (const uLang::CClass* Class = ClassIdentifier.GetClass(*SemanticProgram))
			{
				const uLang::CClass& ClassDefinition = *Class->_Generalized;
				if (uLang::CAstNode* ClassDefinitionNode = ClassDefinition.GetAstNode())
				{
					const uLang::CAstPackage* Package = ClassDefinition._EnclosingScope.GetPackage();
					const uLang::CUTF8String& PackageName = Package->_Name;
					ClassDefinition.GetScopePath(VersePathBuilder);
					CheckForPreloadReference(CurrentPackage->_Name, VersePathBuilder);
					if (TryPushNewDefinition(PackageName, VersePathBuilder, *ClassDefinitionNode))
					{
						bProcessingDefinition = true;
						ProcessClassDefinition(ClassDefinition);
					}
				}
			}
			break;
		}
		case uLang::EAstNodeType::Definition_TypeAlias:
		{
			const uLang::CExprTypeAliasDefinition& TypeAliasDefinition = static_cast<const uLang::CExprTypeAliasDefinition&>(AstNode);
			if (TypeAliasDefinition._TypeAlias)
			{
				const uLang::CTypeAlias& TypeAlias = *TypeAliasDefinition._TypeAlias;
				const uLang::CAstPackage* Package = TypeAlias._EnclosingScope.GetPackage();
				const uLang::CUTF8String& PackageName = Package->_Name;
				TypeAlias.GetPath(VersePathBuilder, '.', uLang::EPathMode::Default);
				if (TryPushNewDefinition(PackageName, VersePathBuilder, AstNode))
				{
					bProcessingDefinition = true;
					ProcessTypeAlias(TypeAlias);
				}
			}
			break;
		}
		case uLang::EAstNodeType::Identifier_TypeAlias:
		{
			const uLang::CExprIdentifierTypeAlias& TypeAliasIdentifier = static_cast<const uLang::CExprIdentifierTypeAlias&>(AstNode);
			const uLang::CTypeAlias& TypeAlias = TypeAliasIdentifier._TypeAlias;
			if (uLang::CAstNode* TypeAliasDefinitionNode = TypeAlias.GetAstNode())
			{
				const uLang::CAstPackage* Package = TypeAlias._EnclosingScope.GetPackage();
				const uLang::CUTF8String& PackageName = Package->_Name;
				TypeAlias.GetPath(VersePathBuilder, '.', uLang::EPathMode::Default);
				if (TryPushNewDefinition(PackageName, VersePathBuilder, *TypeAliasDefinitionNode))
				{
					bProcessingDefinition = true;
					ProcessTypeAlias(TypeAlias);
					// The generic walk below only covers the identifier's own children, so walk the alias definition to reach the aliased type.
					TypeAliasDefinitionNode->VisitChildren(*this);
				}
			}
			break;
		}
	}

	AstNode.VisitChildren(*this);

	// After the recursive call, persist all assets found in our stack for the identifier being processed.
	if (bProcessingDefinition)
	{
		FPackageVersePath PackageVersePath = DefinitionStack.Pop(EAllowShrinking::No);
		ProcessingNodes.Remove(PackageVersePath.Node);

		if (PackageVersePath.AssetStartIndex != AssetStack.Num() || !PackageVersePath.PackageVersePathAssetsToImport.IsEmpty())
		{
			FVersePathAssetPathMap& VersePathAssetPathMap = PackageToUsedAssets.FindOrAdd(PackageVersePath.PackageName);
			TSet<FName>& VersePathAssets = VersePathAssetPathMap.FindOrAdd(PackageVersePath.VersePath);

			// Capture this definition's DIRECT (single-hop) deps now, BEFORE the transitive flatten below.
			{
				FVersePathDeps& DepsNode = PackageToDepsGraph.FindOrAdd(PackageVersePath.PackageName).FindOrAdd(PackageVersePath.VersePath);
				DepsNode.DirectAssets.Reserve(AssetStack.Num() - PackageVersePath.AssetStartIndex);
				for (int32 DirectIndex = PackageVersePath.AssetStartIndex; DirectIndex < AssetStack.Num(); ++DirectIndex)
				{
					DepsNode.DirectAssets.Add(AssetStack[DirectIndex]);
				}
				DepsNode.DefinitionEdges.Reserve(PackageVersePath.PackageVersePathAssetsToImport.Num());
				for (const TPair<uLang::CUTF8String, uLang::CUTF8String>& Edge : PackageVersePath.PackageVersePathAssetsToImport)
				{
					DepsNode.DefinitionEdges.Emplace(FULangConversionUtils::ULangStrToFName(Edge.Key), Edge.Value);
				}
			}

			// The intuition here is to reserve enough space in `VersePathAssets` so that all the items we
			// want to add from `AssetStack` will fit. EG.
			// ```
			//   VersePathAssets.Reserve(VersePathAssets.Num() + AssetStack.Num() - PackageVersePath.AssetStartIndex);
			// ```
			// But that intuition is wrong! If we're re-adding assets that are already in the set then
			// we burn *alot* of time resizing the set for no benefit (like perf degrades by 2.97x).

			int32 Index = AssetStack.Num();
			while (--Index >= PackageVersePath.AssetStartIndex)
			{
				// Another counter-intuitive behavior here - `TSet::Add` unconditionally adds the item to its
				// underlying array, and then works out if it should have added it (EG. it adds, checks, and
				// then removes). This means we often end up doing a lot of expensive operations wastefully.
				// So we check first whether its there before adding. The next thing you might think to reach
				// for is `FindOrAdd`, but because we don't inline `FindOrAddByHash`, and we don't actually
				// need the resulting data here, calling `FindOrAdd` would be 1.42x slower here.
				if (!VersePathAssets.Contains(AssetStack[Index]))
				{
					VersePathAssets.Add(AssetStack[Index]);
				}

				if (!PackageVersePath.bExportAssets)
				{
					AssetStack.Pop(EAllowShrinking::No);
				}
			}

			// If our definition includes other definition verse paths, add the assets from those now
			for (const TPair<uLang::CUTF8String, uLang::CUTF8String>& Pair : PackageVersePath.PackageVersePathAssetsToImport)
			{
				const uLang::CUTF8String& PackageName = Pair.Key;
				const uLang::CUTF8String& VersePath = Pair.Value;
				TSet<FName> AssetsToAdd;
				if (FVersePathAssetPathMap* ReferencedVersePathAssetPathMap = PackageToUsedAssets.Find(PackageName))
				{
					if (TSet<FName>* PathAssets = ReferencedVersePathAssetPathMap->Find(VersePath))
					{
						AssetsToAdd.Append(*PathAssets);
					}
				}
				VersePathAssets.Append(AssetsToAdd);
			}

			if (DefinitionStack.IsEmpty())
			{
				AssetStack.Reset();
			}
		}
	}
}

void FAssetUsageVisitor::ProcessClassDefinition(const uLang::CClass& ClassDefinition)
{
	// Iterate a class definition to collect assets it might reference
	// Also check if it imports a class generated asset
	uLang::TOptional<uLang::CUTF8String> MaybeImportPath = ClassDefinition.GetAttributes().GetAttributeTextValue(LinkerImportAttrClass, *SemanticProgram);
	if (MaybeImportPath)
	{
		if (MaybeImportPath->ToStringView().EndsWith("_C"))
		{
			AddUsedAsset(*MaybeImportPath);
		}
	}

	if (uLang::CAstNode* DefinitionNode = ClassDefinition.GetAstNode())
	{	
		if (Verse::bProcessPreloadAttributes)
		{
			const bool bHasPreloadAttribute = ClassDefinition.HasAttributeClass(PreloadAttrClass, *SemanticProgram);
			if (bHasPreloadAttribute)
			{
				PreloadScopePathStack.Push(DefinitionStack.Top().VersePath);
			}
			DefinitionNode->VisitChildren(*this);
			if (bHasPreloadAttribute)
			{
				PreloadScopePathStack.Pop();
			}
		}
		else
		{
			DefinitionNode->VisitChildren(*this);
		}

		if (SolarisIde_Impl::bProcessSuperclassForAssetDependency && ClassDefinition._Superclass && !ClassDefinition.IsNative())
		{
			if (uLang::CAstNode* SuperDefinitionNode = ClassDefinition._Superclass->GetAstNode())
			{
				VisitElement(*SuperDefinitionNode);
			}
		}
	}
}
void FAssetUsageVisitor::ProcessInvocation(const uLang::CExprInvocation& Invocation)
{
	using namespace uLang;

	const uLang::CExprIdentifierFunction* CalleeFunc = AsNullable<uLang::CExprIdentifierFunction>(Invocation.GetCallee());
	if (!CalleeFunc)
	{
		return;
	}

	// We only support looking for three different function calls:
	// (/Verse.org/Assets)MakeAsset(asset, "/Asset/Path")
	// (/Verse.org/Assets)MakeTextureAsset("/Asset/Path", Width, Height)
	// (/Verse.org/Assets/asset:)SetPath("some string literal")
	// 
	// note: explicit qualification in the source isn't required; we only check 
	// that the function callee resolves to the correct path by the time we get here.
	const TSPtr<CExpressionBase>& Argument = Invocation.GetArgument();
	if (const uLang::CExprString* AssetPathLiteral = AsNullable<uLang::CExprString>(Argument))
	{
		const uLang::CUTF8String QualifiedName = GetQualifiedNameString(CalleeFunc->_Function);
		if (QualifiedName == "(/Verse.org/Assets/asset:)SetPath"
#if WITH_VERSE_TEST
			|| QualifiedName == "(/Verse.org/Tests/VerseTestScriptCmd/asset:)SetPath"
#endif
			)
		{
			AddUsedAsset(AssetPathLiteral->_String);
			return;
		}
	}

	if (Argument && Argument->GetNodeType() == uLang::EAstNodeType::Invoke_MakeTuple)
	{
		const uLang::CExprIdentifierFunction& IdentifierFunctionExpr = *Invocation.GetCallee().As<uLang::CExprIdentifierFunction>();
		const uLang::CExprMakeTuple& MakeTupleExpr = *Invocation.GetArgument().As<uLang::CExprMakeTuple>();
		if (MakeTupleExpr.GetSubExprs().Num() == 2
			&& MakeTupleExpr.GetSubExprs()[0]->GetNodeType() == uLang::EAstNodeType::Identifier_Class
			&& MakeTupleExpr.GetSubExprs()[1]->GetNodeType() == uLang::EAstNodeType::Literal_String)
		{
			const uLang::CUTF8String QualifiedName = GetQualifiedNameString(CalleeFunc->_Function);
			if (QualifiedName == "(/Verse.org/Assets:)MakeAsset"
#if WITH_VERSE_TEST
				|| QualifiedName == "(/Verse.org/Tests/VerseTestScriptCmd:)MakeAsset"
#endif
				)
			{
				// Found! Add the asset path to the used asset map
				const uLang::CExprString& StringExpr = *MakeTupleExpr.GetSubExprs()[1].As<uLang::CExprString>();
				AddUsedAsset(StringExpr._String);

				// While a @preload class scope is active, also register the item's ItemDefinitionAsset for
				// preload. Gate on the MakeAsset type being item_definition so we preload only the item
				// definition, not every mesh/texture/sound the class references. The object path is resolved
				// to a primary asset id via the Asset Registry (already used here, see ProcessTypeAlias),
				// keyed by the enclosing @preload class's Verse path so class references trigger the preload.
				if (Verse::bProcessPreloadAttributes && !PreloadScopePathStack.IsEmpty())
				{
					const uLang::CExprIdentifierClass& AssetClassIdent = *MakeTupleExpr.GetSubExprs()[0].As<uLang::CExprIdentifierClass>();
					const uLang::CClass* AssetClass = AssetClassIdent.GetClass(*SemanticProgram);
					if (AssetClass && GetQualifiedNameString(*AssetClass) == "(/UnrealEngine.com/Itemization:)item_definition")
					{
						const FString ObjectPath = FULangConversionUtils::ULangStrToFString(StringExpr._String);
						const char* VersePathName = PreloadScopePathStack.Top().AsCString();

						// This can run before the AssetRegistry has finished gathering or before the item's plugin is
						// mounted, so the lookup below may miss. Keep the path so the digest re-resolves it when cooked.
						PackageToPreloadObjectPaths.FindOrAdd(CurrentPackage->_Name).FindOrAdd(VersePathName).Add(FSoftObjectPath(ObjectPath));

						const FAssetData AssetData = FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
						if (const FPrimaryAssetId PreloadId = AssetData.GetPrimaryAssetId(); PreloadId.IsValid())
						{
							PreloadAssetList.FindOrAdd(VersePathName).Add(PreloadId);
							PackageToPreloadAssets.FindOrAdd(CurrentPackage->_Name).FindOrAdd(VersePathName).Add(PreloadId);
						}
					}
				}
				return;
			}
		}
		else if (MakeTupleExpr.GetSubExprs().Num() == 3
			&& MakeTupleExpr.GetSubExprs()[0]->GetNodeType() == uLang::EAstNodeType::Literal_String
			&& MakeTupleExpr.GetSubExprs()[1]->GetNodeType() == uLang::EAstNodeType::Literal_Number
			&& MakeTupleExpr.GetSubExprs()[2]->GetNodeType() == uLang::EAstNodeType::Literal_Number)
		{
			const uLang::CUTF8String QualifiedName = GetQualifiedNameString(CalleeFunc->_Function);
			if (QualifiedName == "(/Verse.org/Assets:)MakeTextureAsset"
#if WITH_VERSE_TEST
				|| QualifiedName == "(/Verse.org/Tests/VerseTestScriptCmd:)MakeTextureAsset"
#endif
				)
			{
				// Found! Add the asset path to the used asset map
				const uLang::CExprString& StringExpr = *MakeTupleExpr.GetSubExprs()[0].As<uLang::CExprString>();
				AddUsedAsset(StringExpr._String);
				return;
			}
		}
	}

	if(uLang::CAstNode* FunctionNode = CalleeFunc->_Function.GetAstNode())
	{
		VisitElement(*FunctionNode);
	}
}

void FAssetUsageVisitor::ProcessDataDefinition(const uLang::CDataDefinition& DataDefinition)
{
	// Materials now use a 'MaterialPath' member again to store their asset path
	// Pattern match MaterialPath:string = "/Asset/Path"
	const uLang::CUTF8String QualifiedName = GetQualifiedNameString(DataDefinition.GetBaseOverriddenDefinition());
	if (QualifiedName == "(/Verse.org/Assets/material:)MaterialPath")
	{
		const uLang::CExprDefinition* DefinitionAst = DataDefinition.GetAstNode();
		if (DefinitionAst && DefinitionAst->Value() && DefinitionAst->Value()->GetNodeType() == uLang::EAstNodeType::Invoke_Type)
		{
			const uLang::CExprInvokeType& InvokeTypeExpr = *DefinitionAst->Value().As<uLang::CExprInvokeType>();
			if (InvokeTypeExpr._Argument && InvokeTypeExpr._Argument->GetNodeType() == uLang::EAstNodeType::Literal_String)
			{
				const uLang::CExprString& StringExpr = *InvokeTypeExpr._Argument.As<uLang::CExprString>();

				// Found! Add the asset path to the used asset map
				AddUsedAsset(StringExpr._String);
			}
		}
	}

	// Asset aliases emitted for redirectors (`OldName_asset:mesh = Folder.NewName_asset`) only reference the destination,
	// so the redirector itself has to be found through the alias name, like the class aliases in ProcessTypeAlias.
	const uLang::CAstPackage* DefinitionPackage = DataDefinition._EnclosingScope.GetPackage();
	if (DefinitionPackage && DefinitionPackage->_bEnableAssetRedirectorReflection && DataDefinition.HasAttributeClass(DeprecatedAttrClass, *SemanticProgram))
	{
		uLang::CUTF8StringBuilder RelativePathBuilder;
		DataDefinition._EnclosingScope.GetScopePath(RelativePathBuilder, '/', uLang::EPathMode::PackageRelative);

		FString AssetName = FULangConversionUtils::ULangStrToFString(DataDefinition.AsNameCString());
		AssetName.RemoveFromEnd(Verse::AssetReflection::ToString(Verse::AssetReflection::ESuffix::Asset));

		if (RelativePathBuilder.IsFilled())
		{
			RelativePathBuilder.Append('/');
		}
		RelativePathBuilder.Append(FULangConversionUtils::FStringToULangStr(AssetName).ToStringView());

		TryAddRedirectorAsset(*DefinitionPackage, RelativePathBuilder.MoveToString());
	}
}

void FAssetUsageVisitor::ProcessTypeAlias(const uLang::CTypeAlias& TypeAlias)
{
	const uLang::CAstPackage* AliasPackage = TypeAlias._EnclosingScope.GetPackage();
	if (!ensure(AliasPackage))
	{
		return;
	}

	// Process class aliases that represent Asset redirectors.
	if (AliasPackage->_bEnableAssetRedirectorReflection)
	{
		if (const uLang::CTypeBase* ToType = TypeAlias.GetType())
		{
			const uLang::CNormalType& ConcreteType = ToType->GetNormalType();
			if (ConcreteType.GetKind() == uLang::ETypeKind::Class)
			{
				// Add redirector target as dependency
				const uLang::CClass* TargetClass = static_cast<const uLang::CClass*>(&ConcreteType);
				const uLang::CClass& TargetClassDefinition = *TargetClass->_Generalized;
				if (uLang::CAstNode* TargetClassDefinitionNode = TargetClassDefinition.GetAstNode())
				{
					VisitElement(*TargetClassDefinitionNode);
				}

				TryAddRedirectorAsset(*AliasPackage, TypeAlias.GetPath('/', uLang::EPathMode::PackageRelative));
			}
		}
	}
}

bool FAssetUsageVisitor::TryAddRedirectorAsset(const uLang::CAstPackage& AliasPackage, const uLang::CUTF8String& PackageRelativePath)
{
	// Asset reflection names the asset package after the content mount point (see GetVerseNameAndPathForPackage), so the
	// mount point is recovered from the package name. The Verse root module name is not guaranteed to match it.
	const FString MountPointName = Verse::FPackageName::GetMountPointName(*FULangConversionUtils::ULangStrToFString(AliasPackage._Name));
	const FString RedirectorPackageName = FString::Format(TEXT("/{0}/{1}"), { *MountPointName, *FULangConversionUtils::ULangStrToFString(PackageRelativePath) });

	// The alias is named after the redirector object itself (see FInstancedAssetQueryOutput::AddRedirectorFragment).
	const FString RedirectorAssetName = FPackageName::GetShortName(RedirectorPackageName);
	const FTopLevelAssetPath ObjectPath = FTopLevelAssetPath(FName(*RedirectorPackageName), FName(*RedirectorAssetName));
	const FAssetData RedirectorAsset = FAssetRegistryModule::GetRegistry().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
	if (!RedirectorAsset.IsValid() || !RedirectorAsset.IsRedirector())
	{
		UE_LOGF(LogSolarisIde, Verbose, "Redirector alias '%ls' in package '%ls': '%ls' is invalid or not a redirector.",
			*FULangConversionUtils::ULangStrToFString(PackageRelativePath), *FULangConversionUtils::ULangStrToFString(AliasPackage._Name), *ObjectPath.ToString());
		return false;
	}

	UE_LOGF(LogSolarisIde, Verbose, "Redirector alias '%ls' in package '%ls': Recorded redirector '%ls'.",
		*FULangConversionUtils::ULangStrToFString(PackageRelativePath), *FULangConversionUtils::ULangStrToFString(AliasPackage._Name), *ObjectPath.ToString());
	AddUsedAsset(FULangConversionUtils::FStringToULangStr(RedirectorAsset.GetObjectPathString()));
	return true;
}

void FAssetUsageVisitor::AddUsedAsset(const uLang::CUTF8String& AssetPathString)
{
	checkf(!DefinitionStack.IsEmpty(), TEXT("When adding an asset there should always be a definition on the stack. A definition use case must be missing."));

	// Add the package name, not the object path
	const FName AssetPath = FName(*FPackageName::ObjectPathToPackageName(FULangConversionUtils::ULangStrToFString(AssetPathString)));
	AssetStack.Add(AssetPath);
}

uLang::TSRef<uLang::CDiagnostics> CreateDiagnostics(const TSharedRef<ISolarisIdeDiagnostics>& IdeDiagnostics)
{
	uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();

	Diagnostics->OnGlitchEvent().Subscribe(
		[&IdeDiagnostics](const uLang::TSRef<uLang::SGlitch>& Glitch)
		{
			FSolDiagnostic UeDiagnostic = SolBuildDiagnosticUtils::MakeSolDiagnosticFromGlitch(*Glitch);
			IdeDiagnostics->OnBuildDiagnostic(UeDiagnostic);
		});

	Diagnostics->OnBuildStatisticEvent().Subscribe(
		[&IdeDiagnostics](const uLang::SBuildEventInfo& EventInfo)
		{
			IdeDiagnostics->OnBuildStatistic(EventInfo);
		});
	return Diagnostics;
}

/* FVerseSymbolIndexSourceInjection
 *****************************************************************************/
 // Build a definition's qualified name relative to its enclosing package.
 // Precondition: Def._EnclosingScope.GetPackage() is non-null. The compiler creates every
 // definition inside a CModulePart (or a scope nested within one), and CModuleParts always
 // belong to a CAstPackage — so this holds for definitions reached by the part-walk in
 // CollectFromPart and for definitions resolved from identifiers in
 // FVerseSymbolIndexReferenceVisitor alike.
AUTORTFM_DISABLE static FString GetPackageRelativeQualifiedName(const uLang::CDefinition& Def)
{
	checkf(Def._EnclosingScope.GetPackage() != nullptr,
		TEXT("GetPackageRelativeQualifiedName called on a definition with no enclosing package"));
	const uLang::CUTF8String ScopePath = Def._EnclosingScope.GetScopePath('.', uLang::CScope::EPathMode::PackageRelative);
	const FString ScopeStr = UTF8_TO_TCHAR(ScopePath.AsCString());
	const FString DefName = UTF8_TO_TCHAR(Def.AsNameCString());
	// Empty ScopeStr means the def lives directly at the package root.
	return ScopeStr.IsEmpty() ? DefName : (ScopeStr + TEXT(".") + DefName);
}
// Collects cross-package identifier references from a source-compiled package's AST.
// Must run on the source pass: the later external pass compiles from digests, which
// hold only the public interface (no function bodies) and report the digest as the file.
struct AUTORTFM_DISABLE FVerseSymbolIndexReferenceVisitor : public uLang::SAstVisitor
{
	const uLang::CSemanticProgram& Program;
	const uLang::CUTF8String& ConsumerPackageName;
	// One TSV row per reference: "ConsumerFile\tReferencedSymbol\tQualifiedName\tReferencedPackage"
	TArray<FString>& OutRows;

	FVerseSymbolIndexReferenceVisitor(const uLang::CSemanticProgram& InProgram, const uLang::CUTF8String& InConsumerPackageName, TArray<FString>& InOutRows)
		: Program(InProgram)
		, ConsumerPackageName(InConsumerPackageName)
		, OutRows(InOutRows)
	{
	}

	virtual void Visit(const char* FieldName, uLang::CAstNode& AstNode) override
	{
		VisitElement(AstNode);
	}

	virtual void VisitElement(uLang::CAstNode& AstNode) override
	{
		switch (AstNode.GetNodeType())
		{
		case uLang::EAstNodeType::Identifier_Class:
			if (const uLang::CClass* Class = static_cast<const uLang::CExprIdentifierClass&>(AstNode).GetClass(Program))
			{
				AddReference(AstNode, *Class);
			}
			break;
		case uLang::EAstNodeType::Identifier_Function:
			AddReference(AstNode, static_cast<const uLang::CExprIdentifierFunction&>(AstNode)._Function);
			break;
		case uLang::EAstNodeType::Identifier_Data:
			AddReference(AstNode, static_cast<const uLang::CExprIdentifierData&>(AstNode)._DataDefinition);
			break;
		default:
			break;
		}
		AstNode.VisitChildren(*this);
	}

	void AddReference(const uLang::CAstNode& IdentifierNode, const uLang::CDefinition& ReferencedDefinition)
	{
		// Non-null for any resolved identifier: definitions are always created inside a CModulePart,
		// which always has an enclosing package (see GetPackageRelativeQualifiedName).
		const uLang::CAstPackage* ReferencedPackage = ReferencedDefinition._EnclosingScope.GetPackage();
		if (!ensureMsgf(ReferencedPackage, TEXT("VerseSymbolIndex: referenced definition '%s' has no enclosing package"), UTF8_TO_TCHAR(ReferencedDefinition.AsNameCString())))
		{
			return;
		}
		if (ReferencedPackage->_Name == ConsumerPackageName)
		{
			return;
		}
		// Skip the compiler's notional built-in package. With bodies included, every operator on a
		// built-in type (+, -, =, <, ...) resolves there. Those definitions are created by the compiler,
		// not by any .verse file, so no Verse change can rename or remove them and the breakage check
		// never asks about them; recording them only bloats the blobs. Operators defined in Verse
		// source (e.g. a vector3 '+' overload) live in normal packages and are still recorded.
		if (ReferencedPackage == Program._BuiltInPackage.Get())
		{
			return;
		}
		const Verse::Vst::Node* VstNode = IdentifierNode.GetMappedVstNode();
		if (!VstNode)
		{
			return;
		}
		const uLang::CUTF8String& ConsumerFile = VstNode->GetSnippetPath();
		const char* SymbolName = ReferencedDefinition.AsNameCString();
		if (ConsumerFile.IsEmpty() || !SymbolName || SymbolName[0] == '\0')
		{
			return;
		}
		OutRows.Add(FString::Printf(TEXT("%s\t%s\t%s\t%s"),
			UTF8_TO_TCHAR(ConsumerFile.AsCString()),
			UTF8_TO_TCHAR(SymbolName),
			*GetPackageRelativeQualifiedName(ReferencedDefinition),
			UTF8_TO_TCHAR(ReferencedPackage->_Name.AsCString())));
	}
};
// Captures source file paths for definitions during SOURCE compilation passes.
// When a package is compiled as "source" (not external/digest), the definitions'
// VstNode->GetSnippetPath() returns the real .verse/.native.verse file path.
// This data is lost when the package is later recompiled as "external" (using digests).
// The symbol index commandlet reads this map to produce correct file paths in blobs.
//
// For asset-reflected definitions, uses @import_as attribute (UE package path) and
// FPackageName to resolve to the real .uasset file on disk.
class AUTORTFM_DISABLE FVerseSymbolIndexSourceInjection : public uLang::IPostSemAnalysisInjection
{
public:
	virtual bool Ingest(
		const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult,
		const uLang::SProgramContext& ProgramContext,
		const uLang::SBuildContext& BuildContext) override;
	// Map from "PackageName:QualifiedDefName" → "SourceFilePath:Line"
	// Accumulated across compile passes. Only populated for source-compiled packages.
	TMap<FString, FString> DefSourcePaths;
	// Path to write the DefSourcePaths map (TSV file). Set from command line.
	// Cross-package references are appended per pass to source_references.tsv in the same
	// directory (see Ingest). Deliberately NOT accumulated in memory: the commandlet deletes that
	// file before each project compile, so its contents are exactly what this build source-compiled.
	FString OutputPath;
	// Stats
	int32 IngestCount = 0;
	int32 SourcePackagesCaptured = 0;
private:
	// Walk a package's definitions starting from its root CModulePart.
	void CollectFromPackage(
		const uLang::CSemanticProgram& Program,
		const uLang::CAstPackage& Package);
	// Walk definitions authored in a single CModulePart. CModulePart belongs to
	// exactly one CAstPackage, so iteration is structurally scoped to that package.
	// For nested modules, descends via the corresponding child part owned by the
	// same package rather than the shared merged CModule.
	void CollectFromPart(
		const uLang::CSemanticProgram& Program,
		const uLang::CModulePart& Part,
		const FString& PackageName,
		const FString& AssetFilePath);
	// Walk definitions inside a non-module CLogicalScope (class, interface, etc).
	// These scopes are not merged across packages, so they are entirely owned by
	// a single CModulePart and need no per-definition filtering.
	void CollectFromNestedScope(
		const uLang::CSemanticProgram& Program,
		const uLang::CLogicalScope& Scope,
		const FString& PackageName,
		const FString& AssetFilePath);
	// Record source-path metadata for a single non-module definition.
	void ProcessDefinition(
		const uLang::CSemanticProgram& Program,
		const uLang::CDefinition& Def,
		const FString& PackageName,
		const FString& AssetFilePath);
};
void FVerseSymbolIndexSourceInjection::CollectFromPackage(
	const uLang::CSemanticProgram& Program,
	const uLang::CAstPackage& Package)
{
	if (!Package._RootModule)
	{
		return;
	}
	FString PkgName = UTF8_TO_TCHAR(Package._Name.AsCString());
	// _RootModule is the CModulePart owned by this package. Walking via the part
	// keeps iteration inside this package — CModuleParts always have an enclosing
	// CAstPackage, whereas the shared CModule does not.
	CollectFromPart(Program, *Package._RootModule, PkgName, TEXT(""));
}
void FVerseSymbolIndexSourceInjection::CollectFromPart(
	const uLang::CSemanticProgram& Program,
	const uLang::CModulePart& Part,
	const FString& PackageName,
	const FString& AssetFilePath)
{
	// CModulePart isn't a CLogicalScope and doesn't own its own definition list.
	// The merged CModule it belongs to does, and each definition's _EnclosingScope
	// identifies the originating part. Iterate the merged module and restrict to
	// definitions authored in THIS part — that gives us per-package scoping
	// structurally rather than via a runtime package check.
	const uLang::CModule* Module = Part.GetModule();
	if (!Module)
	{
		return;
	}
	const uLang::CAstPackage* PartPackage = Part.GetPackage();
	for (const uLang::TSRef<uLang::CDefinition>& Def : Module->GetDefinitions())
	{
		if (Def->_EnclosingScope.GetModulePart() != &Part)
		{
			continue;
		}
		if (Def->GetKind() == uLang::CDefinition::EKind::Enumerator)
		{
			continue;
		}
		// Nested modules: descend into the child module's CModulePart owned by
		// our package rather than the shared merged CModule (which contains
		// foreign defs from other packages' parts).
		if (Def->GetKind() == uLang::CDefinition::EKind::Module)
		{
			const uLang::CModule& ChildModule = Def->AsChecked<uLang::CModule>();
			for (const uLang::CModulePart* ChildPart : ChildModule.GetParts())
			{
				if (ChildPart && ChildPart->GetPackage() == PartPackage)
				{
					CollectFromPart(Program, *ChildPart, PackageName, AssetFilePath);
				}
			}
			continue;
		}
		ProcessDefinition(Program, *Def, PackageName, AssetFilePath);
	}
}
void FVerseSymbolIndexSourceInjection::CollectFromNestedScope(
	const uLang::CSemanticProgram& Program,
	const uLang::CLogicalScope& Scope,
	const FString& PackageName,
	const FString& AssetFilePath)
{
	for (const uLang::TSRef<uLang::CDefinition>& Def : Scope.GetDefinitions())
	{
		if (Def->GetKind() == uLang::CDefinition::EKind::Enumerator)
		{
			continue;
		}
		// Modules nested inside non-module scopes (classes/interfaces) aren't
		// currently emitted by Verse. If they ever are, they need to funnel back
		// through CollectFromPart so part-level scoping applies — skip for now.
		if (Def->GetKind() == uLang::CDefinition::EKind::Module)
		{
			continue;
		}
		ProcessDefinition(Program, *Def, PackageName, AssetFilePath);
	}
}
void FVerseSymbolIndexSourceInjection::ProcessDefinition(
	const uLang::CSemanticProgram& Program,
	const uLang::CDefinition& Def,
	const FString& PackageName,
	const FString& AssetFilePath)
{
	const uLang::CClass* ImportAsAttr = Program._import_as_attribute.Get();
	// Source file path from VstNode.
	const uLang::CExpressionBase* AstNode = Def.GetAstNode();
	if (!AstNode) return;
	const Verse::Vst::Node* VstNode = AstNode->GetMappedVstNode();
	if (!VstNode || !VstNode->Whence().IsValid()) return;
	const uLang::CUTF8String& RawFilePath = VstNode->GetSnippetPath();
	if (RawFilePath.IsEmpty()) return;
	FString DefName = UTF8_TO_TCHAR(Def.AsNameCString());
	FString QualifiedName = GetPackageRelativeQualifiedName(Def);
	FString FilePathStr = UTF8_TO_TCHAR(RawFilePath.AsCString());
	int32 Line = VstNode->Whence().BeginRow() + 1;
	// For asset-reflected definitions (generated .assets.verse), resolve to the
	// real .uasset path. Child definitions inherit the parent's resolved path.
	FString ResolvedAssetPath = AssetFilePath;
	// TODO(verse-symbol-index): this name-matching is fragile — depends on the
	// snippet path ending with ".assets.verse" AND on the generated type name
	// matching the .uasset filename 1:1. Proper fix is to widen @asset_locus
	// usage (today only UMG widgets use it) and read the disk path from there.
	if (ResolvedAssetPath.IsEmpty() && FilePathStr.Contains(TEXT(".assets.verse")))
	{
		// Try @import_as first — gives the explicit UE package path.
		if (ImportAsAttr)
		{
			uLang::TOptional<uLang::CUTF8String> ImportPath = Def.GetAttributes().GetAttributeTextValue(ImportAsAttr, Program);
			if (ImportPath.IsSet())
			{
				FString PkgPath = UTF8_TO_TCHAR(ImportPath->AsCString());
				int32 LastDot = INDEX_NONE;
				PkgPath.FindLastChar(TEXT('.'), LastDot);
				if (LastDot != INDEX_NONE)
				{
					PkgPath = PkgPath.Left(LastDot);
				}
				FString DiskPath;
				if (FPackageName::TryConvertLongPackageNameToFilename(PkgPath, DiskPath, TEXT(".uasset")))
				{
					ResolvedAssetPath = FPaths::ConvertRelativePathToFull(DiskPath);
				}
			}
		}
		// No @import_as — build the UE package path from the package GUID + scope.
		// GetScopePath(PackageRelative) returns the scope path stripped of the
		// VersePath prefix, so prepending the package GUID forms the UE path:
		// /{PackageName}/{scope}/{DefName}.
		if (ResolvedAssetPath.IsEmpty())
		{
			uLang::CUTF8String RelativeScope = Def._EnclosingScope.GetScopePath('/', uLang::CScope::EPathMode::PackageRelative);
			FString RelativePath = UTF8_TO_TCHAR(RelativeScope.AsCString());
			FString UEPackagePath = FString::Printf(TEXT("/%s%s%s/%s"),
				*PackageName,
				RelativePath.IsEmpty() ? TEXT("") : TEXT("/"),
				*RelativePath,
				*DefName);
			UEPackagePath.ReplaceInline(TEXT("//"), TEXT("/"));
			FString DiskPath;
			if (FPackageName::TryConvertLongPackageNameToFilename(UEPackagePath, DiskPath, TEXT(".uasset")))
			{
				ResolvedAssetPath = FPaths::ConvertRelativePathToFull(DiskPath);
			}
		}
	}
	FString FinalPath;
	if (!ResolvedAssetPath.IsEmpty())
	{
		FinalPath = ResolvedAssetPath;
		Line = 0; // line numbers are meaningless for assets
	}
	else
	{
		FinalPath = FilePathStr;
	}
	// Store: "PackageName:QualifiedName" → "FilePath:Line"
	FString Key = PackageName + TEXT(":") + QualifiedName;
	FString Value = FinalPath + TEXT(":") + FString::FromInt(Line);
	DefSourcePaths.Add(Key, Value);
	// Recurse into class/interface bodies. These scopes are not merged across
	// packages, so part-level filtering isn't required.
	if (const uLang::CLogicalScope* NestedScope = Def.DefinitionAsLogicalScopeNullable())
	{
		CollectFromNestedScope(Program, *NestedScope, PackageName, ResolvedAssetPath);
	}
}
bool FVerseSymbolIndexSourceInjection::Ingest(
	const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult,
	const uLang::SProgramContext& ProgramContext,
	const uLang::SBuildContext& BuildContext)
{
	IngestCount++;
	if (!SemanticResult->_AstProject)
	{
		return false;
	}
	int32 SourceCount = 0;
	int32 ExternalCount = 0;
	// Consumer PackageName → its cross-package reference rows, for packages source-compiled in
	// THIS pass only (see FVerseSymbolIndexReferenceVisitor). Local on purpose — see OutputPath.
	TMap<FString, TArray<FString>> PassReferences;
	for (const uLang::TSRef<uLang::CAstCompilationUnit>& Unit : SemanticResult->_AstProject->OrderedCompilationUnits())
	{
		for (const uLang::TSRef<uLang::CAstPackage>& Package : Unit->Packages())
		{
			if (Package->_Role != uLang::EPackageRole::Source)
			{
				ExternalCount++;
				continue;
			}
			SourceCount++;
			CollectFromPackage(*SemanticResult, *Package);
			if (uLang::CAstPackage* AstPkg = Package->_RootModule ? Package->_RootModule->GetIrPackage() : nullptr)
			{
				TArray<FString>& Rows = PassReferences.FindOrAdd(UTF8_TO_TCHAR(Package->_Name.AsCString()));
				Rows.Reset();
				FVerseSymbolIndexReferenceVisitor Visitor(*SemanticResult, Package->_Name, Rows);
				AstPkg->VisitChildren(Visitor);
			}
		}
	}
	SourcePackagesCaptured += SourceCount;
	UE_LOGF(LogSolarisIde, Log, "VerseSymbolIndex injection [pass %d]: %d source, %d external packages, %d total paths captured",
		IngestCount, SourceCount, ExternalCount, DefSourcePaths.Num());
	// Write the accumulated path map to disk so the commandlet can read it.
	if (!OutputPath.IsEmpty() && DefSourcePaths.Num() > 0)
	{
		FString Content;
		for (const auto& Entry : DefSourcePaths)
		{
			Content += Entry.Key + TEXT("\t") + Entry.Value + TEXT("\n");
		}
		const FString ParentDir = FPaths::GetPath(OutputPath);
		if (!ParentDir.IsEmpty() && !IFileManager::Get().DirectoryExists(*ParentDir))
		{
			IFileManager::Get().MakeDirectory(*ParentDir, /*Tree=*/true);
		}
		if (FFileHelper::SaveStringToFile(Content, *OutputPath))
		{
			UE_LOGF(LogSolarisIde, Log, "VerseSymbolIndex: wrote %d path entries to %ls", DefSourcePaths.Num(), *OutputPath);
		}
		else
		{
			UE_LOGF(LogSolarisIde, Error, "VerseSymbolIndex: failed to write %d path entries to %ls", DefSourcePaths.Num(), *OutputPath);
		}
	}
	// Same handoff for references. Two row shapes, both keyed by the consumer package:
	//   "ConsumerPackage\t#captured"                                                 (one per source-compiled package)
	//   "ConsumerPackage\tConsumerFile\tReferencedSymbol\tQualifiedName\tReferencedPackage"  (one per reference)
	// The marker row lets the writer tell "captured from source with zero cross-package references"
	// apart from "never captured", so only the latter falls back to the digest walk.
	//
	// APPENDED per pass, not overwritten from an accumulated map. The injection outlives every
	// project compile in this editor process (startup compiles, earlier commandlet iterations), so
	// an accumulated map would re-emit a package captured earlier even when THIS build did not
	// source-compile it — and that stale marker would pass the commandlet's per-package check.
	// Appending only what this pass compiled, into a file the commandlet deletes before each
	// project, makes the file's contents exactly "captured during this build". If a package is
	// source-compiled in several passes of one build, its marker and rows repeat; the loader
	// treats each marker as a reset so the last pass wins.
	if (!OutputPath.IsEmpty() && PassReferences.Num() > 0)
	{
		const FString ReferencesPath = FPaths::GetPath(OutputPath) / TEXT("source_references.tsv");
		FString Content;
		int32 RowCount = 0;
		for (const TPair<FString, TArray<FString>>& Entry : PassReferences)
		{
			Content += Entry.Key + TEXT("\t#captured\n");
			for (const FString& Row : Entry.Value)
			{
				Content += Entry.Key + TEXT("\t") + Row + TEXT("\n");
				RowCount++;
			}
		}
		const FString ParentDir = FPaths::GetPath(ReferencesPath);
		if (!ParentDir.IsEmpty() && !IFileManager::Get().DirectoryExists(*ParentDir))
		{
			IFileManager::Get().MakeDirectory(*ParentDir, /*Tree=*/true);
		}
		// Fixed encoding: AutoDetect could switch to UTF-16 for a pass with a non-ASCII path and
		// corrupt a file earlier passes wrote as ANSI. BOM-less UTF-8 is what LoadFileToString assumes.
		if (FFileHelper::SaveStringToFile(Content, *ReferencesPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
		{
			UE_LOGF(LogSolarisIde, Log, "VerseSymbolIndex: appended %d reference entries for %d source packages to %ls", RowCount, PassReferences.Num(), *ReferencesPath);
		}
		else
		{
			UE_LOGF(LogSolarisIde, Error, "VerseSymbolIndex: failed to append %d reference entries to %ls", RowCount, *ReferencesPath);
		}
	}
	return false;
}
/* FAssetUsageInjection
 *****************************************************************************/
class AUTORTFM_DISABLE FAssetUsageInjection : public uLang::IPostSemAnalysisInjection
{
private:
	//~ Begin IPostSemAnalysisInjection interface
	virtual bool Ingest(const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext) override;
	//~ End IPostSemAnalysisInjection interface

	void Reset();
	void AddExternalPackageAssetDependencies(const uLang::CUTF8String& PackageName, const FVersePathAssetPathMap& VersePathAssetPathMap);
	void AddExternalPackagePreloads(const uLang::CUTF8String& PackageName, const FVersePathPreloadPathMap& VersePathPreloadPathMap);

	// Map of all package + verse path + their used asset references per package
	TMap<uLang::CUTF8String, FVersePathAssetPathMap> PackageToUsedAssets;

	// Per package, per definition, deps (direct assets + definition edges)
	// Follows same lifecyle as PackageToUsedAssets
	TMap<uLang::CUTF8String, FVersePathDepsMap> PackageToDepsGraph;

	// Map of all package + their preload assets available per package
	TMap<uLang::CUTF8String, FVersePathPreloadPathMap> PackageToPreloadAssets;

	// Map of all package + the object paths behind their preload assets, including unresolved ones
	TMap<uLang::CUTF8String, FVersePathPreloadObjectPathMap> PackageToPreloadObjectPaths;

	// Map of all package + their preload asset references per package
	TMap<uLang::CUTF8String, TSet<FPrimaryAssetId>> PackageToPreloadAssetDependencies;

	// Map of all preloadable verse paths and their asset ids
	FVersePathPreloadPathMap PreloadAssetList;

	friend class FSolarisIde;
	friend struct FAssetUsageVisitor;
};

void FAssetUsageInjection::Reset()
{
	PackageToUsedAssets.Empty();
	PackageToDepsGraph.Empty();
	PackageToPreloadAssets.Empty();
	PackageToPreloadObjectPaths.Empty();
	PackageToPreloadAssetDependencies.Empty();
	PreloadAssetList.Empty();
}

void FAssetUsageInjection::AddExternalPackageAssetDependencies(const uLang::CUTF8String& PackageName, const FVersePathAssetPathMap& VersePathAssetPathMap)
{
	if (VersePathAssetPathMap.IsEmpty())
	{
		return;
	}

	FVersePathAssetPathMap& NewVersePathAssetPathMap = PackageToUsedAssets.FindOrAdd(PackageName);
	NewVersePathAssetPathMap = VersePathAssetPathMap;
}

void FAssetUsageInjection::AddExternalPackagePreloads(const uLang::CUTF8String& PackageName, const FVersePathPreloadPathMap& VersePathPreloadPathMap)
{
	if (VersePathPreloadPathMap.IsEmpty())
	{
		return;
	}

	FVersePathPreloadPathMap& NewVersePathPreloadPathMap = PackageToPreloadAssets.FindOrAdd(PackageName);
	NewVersePathPreloadPathMap = VersePathPreloadPathMap;
	PreloadAssetList.Append(NewVersePathPreloadPathMap);
}

bool FAssetUsageInjection::Ingest(const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext)
{
	LLM_SCOPE_BYTAG(SolarisIde_AssetUsage);
	TRACE_CPUPROFILER_EVENT_SCOPE(FAssetUsageInjection::Ingest);
	Reset();

	// Filter packages to process
	TArray<const uLang::CAstPackage*> SourceUserPackages;
	TArray<const uLang::CAstPackage*> SourceUserAssetPackages;
	TArray<const uLang::CAstPackage*> SourceAPIPackages;

	TSharedPtr<ISolarisRuntime> SolarisRuntime = ISolarisModule::Get().GetRuntime();
	for (const uLang::CAstCompilationUnit* CompilationUnit : SemanticResult->_AstProject->OrderedCompilationUnits())
	{
		for (const uLang::CAstPackage* Package : CompilationUnit->Packages())
		{
			const uLang::CUTF8StringView PackageName = Package->_Name.ToStringView();

			const bool bIsUserPackage = Package->_VerseScope == uLang::EVerseScope::PublicUser || Package->_VerseScope == uLang::EVerseScope::InternalUser;
			const bool bIsAPIPackage = Package->_VerseScope == uLang::EVerseScope::PublicAPI || Package->_VerseScope == uLang::EVerseScope::InternalAPI;
			const bool bIsSourcePackage = Package->_Role == uLang::EPackageRole::Source;
			if (!bIsSourcePackage)
			{
				FVersePathAssetPathMap VersePathAssetPathMap;
				if (SolarisRuntime->GetAssetPackageExports(FULangConversionUtils::ULangStrToFName(Package->_Name), VersePathAssetPathMap))
				{
					AddExternalPackageAssetDependencies(Package->_Name, VersePathAssetPathMap);
				}
			}

			if (bIsUserPackage)
			{
				const bool bIsAssetPackage = Verse::FPackageName::GetPackageType((const UTF8CHAR*)Package->_Name.AsUTF8()) == EVersePackageType::Assets;
				if (bIsAssetPackage)
				{
					if (bIsSourcePackage)
					{
						SourceUserAssetPackages.Add(Package);
					}
				}
				else if (bIsSourcePackage && !Package->_bTreatModulesAsImplicit)
				{
					SourceUserPackages.Add(Package);
				}
			}

			if (bIsAPIPackage && Verse::bProcessPreloadAttributes)
			{
				if (bIsSourcePackage)
				{
					SourceAPIPackages.Add(Package);
				}
				else
				{
					FVersePathPreloadPathMap  PreloadAssetsForPath;
					if (SolarisRuntime->GetPackagePreloadExports(FULangConversionUtils::ULangStrToFName(Package->_Name), PreloadAssetsForPath))
					{
						AddExternalPackagePreloads(Package->_Name, PreloadAssetsForPath);
					}
				}
			}
		}
	}	
	FAssetUsageVisitor Visitor(SemanticResult, PackageToUsedAssets, PackageToDepsGraph, PackageToPreloadAssets, PackageToPreloadObjectPaths, PackageToPreloadAssetDependencies, PreloadAssetList);

	// First walk the API Packages to collect preloads
	for (const uLang::CAstPackage* Package : SourceAPIPackages)
	{
		Visitor.VisitPackage(Package, /*bIsUserPackage*/ false);

		const FVersePathPreloadPathMap* VersePathToPreloadPaths = PackageToPreloadAssets.Find(Package->_Name);
		ISolarisModule::Get().GetRuntime()->SetPackagePreloadExports(FULangConversionUtils::ULangStrToFName(Package->_Name), 
			VersePathToPreloadPaths ? *VersePathToPreloadPaths : FVersePathPreloadPathMap{});

		const FVersePathPreloadObjectPathMap* VersePathToPreloadObjectPaths = PackageToPreloadObjectPaths.Find(Package->_Name);
		ISolarisModule::Get().GetRuntime()->SetPackagePreloadExportObjectPaths(FULangConversionUtils::ULangStrToFName(Package->_Name),
			VersePathToPreloadObjectPaths ? *VersePathToPreloadObjectPaths : FVersePathPreloadObjectPathMap{});
	}

	// Now walk all source asset packages to generate an export map
	for (const uLang::CAstPackage* Package : SourceUserAssetPackages)
	{
		Visitor.VisitPackage(Package, /*bIsUserPackage*/ false);
	}

	// Now walk the user packages
	for (const uLang::CAstPackage* Package : SourceUserPackages)
	{
		Visitor.VisitPackage(Package, /*bIsUserPackage*/ true);
	}

	return /*bHaltCompilation=*/false;
}

/* FSolarisIde
 *****************************************************************************/

FSolarisIde::FSolarisIde(const FSolIdeConfig& InConfig, TSharedRef<FSolarisRuntime> InRuntime)
	: Config(InConfig)
	, BackendRevision(0)
	, SourcePackage(uLang::TSRef<uLang::CSourcePackage>::New("SolarisIde", uLang::TSRef<uLang::CSourceModule>::New("")))
	, TargetRuntime(MoveTemp(InRuntime))
{
	uLang::SBuildManagerParams PgmParams;
	// Not kept here: Build() replaces it.
	PgmParams._ExistingProgram = SolarisIde_Impl::MakeNewProgram();
	if (EnumHasAnyFlags(InConfig.Flags, ESolIdeFlags::WithAssetUsage))
	{
		AssetUsageInjection = uLang::TModularFeatureRegHandle<FAssetUsageInjection>();
	}
	if (EnumHasAnyFlags(InConfig.Flags, ESolIdeFlags::WithDefinitionUsageTelemetry))
	{
		DeprecatedUsageTelemetryInjection = uLang::TModularFeatureRegHandle<uLang::CDeprecatedUsageTelemetryInjection>();
	}
	if (EnumHasAnyFlags(InConfig.Flags, ESolIdeFlags::WithNoBackend))
	{
		PgmParams._ToolchainOverrides.Assembler = nullptr;
	}
	MarketplaceInjection = uLang::TModularFeatureRegHandle<FVerseMarketplaceInjection>();
	if (EnumHasAnyFlags(InConfig.Flags, ESolIdeFlags::WithVerseExportMetadata))
	{
		VerseExportMetadataInjection = uLang::TModularFeatureRegHandle<FVerseExportMetadataInjection>();
	}

	// Verse Symbol Index: captures source file paths during source compilation passes.
	// Active when running the VerseSymbolIndex commandlet or when -VerseSymbolIndex flag is set.
	{
		FString RunValue;
		FParse::Value(FCommandLine::Get(), TEXT("Run="), RunValue);
		if (RunValue == TEXT("VerseSymbolIndex") || FParse::Param(FCommandLine::Get(), TEXT("VerseSymbolIndex")))
		{
			SymbolIndexInjection = uLang::TModularFeatureRegHandle<FVerseSymbolIndexSourceInjection>();
			FString SymbolIndexOutput;
			if (FParse::Value(FCommandLine::Get(), TEXT("SymbolIndexOutput="), SymbolIndexOutput))
			{
				// Normalize to absolute first — if the user passes a bare filename
				// (e.g. "symbol_index.json"), FPaths::GetPath returns "" and the
				// resulting "/source_paths.tsv" lands at filesystem root instead
				// of next to the user's output. The commandlet must apply the
				// same normalization so its TSV lookup matches.
				SymbolIndexOutput = FPaths::ConvertRelativePathToFull(SymbolIndexOutput);
				SymbolIndexInjection.GetValue()->OutputPath = FPaths::GetPath(SymbolIndexOutput) / TEXT("source_paths.tsv");
			}
			else
			{
				SymbolIndexInjection.GetValue()->OutputPath = FPaths::ProjectIntermediateDir() / TEXT("VerseSymbolIndex") / TEXT("source_paths.tsv");
			}
			UE_LOGF(LogSolarisIde, Log, UTF8TEXT("VerseSymbolIndex injection enabled — output: %ls"), *SymbolIndexInjection.GetValue()->OutputPath);
		}
	}

	// Register our injection step manually as we don't want the registration that happens with TModularFeatureRegHandle. That would end up registering 
	// multiple injection steps to run based on the number of Ide instances created, which is > 1 is some cases (e.g. VerseScriptTestCmd)
	VersePathInjection = uLang::TSRef<FVersePathInjection>::New();
	{
		uLang::TSRefArray<uLang::IPostSemAnalysisInjection> PostSemAnalysisInjections = uLang::GetModularFeaturesOfType<uLang::IPostSemAnalysisInjection>();
		PostSemAnalysisInjections.Add(VersePathInjection.AsRef());
		PgmParams._ToolchainOverrides.PostSemAnalysisInjections = uLang::Move(PostSemAnalysisInjections);
	}

	BuildManager.SetNew(PgmParams);

	if (!!(Config.Flags & ESolIdeFlags::WithPackageUsage))
	{
		BuildManager->EnablePackageUsage();
	}
}

FSolarisIde::~FSolarisIde()
{
}

bool FSolarisIde::SetSourceProject(const TSharedRef<ISolIdeSourceProject>& Project)
{
	if (!BuildManager)
	{
		return false;
	}

	TSharedRef<FSolIdeSourceProject> ResolvedProject = Solaris_Private::ResolveIdeSourceProject(Project);
	BuildManager->SetSourceProject(ResolvedProject->GetProject());
	return true;
}

bool FSolarisIde::SetBuildManager(const uLang::TSRef<uLang::CProgramBuildManager>& InBuildManager)
{
	BuildManager = InBuildManager;
	return true;
}

void FSolarisIde::SetBuildManagerRef(const uLang::TSRef<uLang::CProgramBuildManager>& InBuildManager)
{
	SetBuildManager(InBuildManager);
}


uLang::TSPtr<uLang::CProgramBuildManager> FSolarisIde::GetBuildManager() const
{
	return BuildManager;
}

TSharedPtr<ISolarisRuntime> FSolarisIde::GetRuntime() const
{
	if (TargetRuntime.IsSet())
	{
		return *TargetRuntime;
	}
	return nullptr;
}

TSharedRef<ISolIdeDataSource> FSolarisIde::AddDataSource(const uLang::CUTF8String& Path)
{
	// Create package for data sources if not yet in existence
	if (DataSources.Num() == 0)
	{
		EnsureDataSourcePackageExists();
	}

	// Ensure new data source is added prior to calling BuildVstFromSource_ForFunction()
	TSharedRef<FSolIdeDataSource> NewDataSource = MakeShared<FSolIdeDataSource>(SharedThis(this), Path);
	DataSources.Add(NewDataSource);

	if (const bool FileLoaded = NewDataSource->LoadFromDisk())
	{
		NewDataSource->ResetFromSourceText(NewDataSource->AccessProgramText());
	}
	return NewDataSource;
}

TSharedRef<ISolIdeDataSource> FSolarisIde::AddDataSource(uLang::TSRef<uLang::ISourceSnippet> InSnippet)
{
	// Create package for data sources if not yet in existence
	if (DataSources.Num() == 0)
	{
		EnsureDataSourcePackageExists();
	}

	// Ensure new data source is added prior to calling BuildVstFromSource_ForFunction()
	TSharedRef<FSolIdeDataSource> NewDataSource = MakeShared<FSolIdeDataSource>(SharedThis(this), InSnippet);
	DataSources.Add(NewDataSource);

	if (NewDataSource->AccessProgramText().IsEmpty())
	{
		if (const bool FileLoaded = NewDataSource->LoadFromDisk())
		{
			NewDataSource->ResetFromSourceText(NewDataSource->AccessProgramText());
		}
	}
	else
	{
		NewDataSource->ResetFromSourceText(NewDataSource->AccessProgramText());
	}

	return NewDataSource;
}

bool FSolarisIde::BuildAll(const FSolIdeBuildSettings& Settings, const TSharedRef<ISolarisIdeDiagnostics>& IdeDiagnostics)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::BuildAll);
	bool bSuccess = false;
	if (BuildManager)
	{
#if WITH_VERSE_VM
		const int32 UseFingerprintsValue = false;
#else
		const int32 UseFingerprintsValue = Verse::CVarUseIncrementalBuildFingerprints.GetValueOnAnyThread();
#endif
		const bool bQualifyIdentifiers = Verse::CVarAutoQualifyBeforeCompile.GetValueOnAnyThread();
		const bool bPrintQualifiedCode = Verse::CVarLogAutoQualifiedCode.GetValueOnAnyThread();

		const bool bVerseWasBlocked = verse::FExecutionContext::SetBlockExecution(true);

		uLang::TSRef<uLang::CDiagnostics> Diagnostics = CreateDiagnostics(IdeDiagnostics);

		// The build's dialect. Every package in a build is compiled with one dialect: BPVerse once the project has turned on
		// Verse UObject binding (the verse.UObjectBinding console variable, which also sets every package's _Dialect in
		// SolarisModule). Settings.Dialect is the explicit choice of hosts without a project config (VerseTestScriptCmd). It
		// reaches the semantic program through SBuildParams, where the reflection binding reads it (CSemanticProgram::_Dialect).
		const uLang::EVerseDialect Dialect = UE::Private::GIsVerseUObjectBindingActive ? uLang::EVerseDialect::BPVerse : Settings.Dialect;

		const uLang::SBuildParams BuildParams{
			._UploadedAtFNVersion = static_cast<uint32_t>(SolarisIde_Impl::VerseUploadedAtFNVersion),
			._CurrentFNVersion = static_cast<uint32_t>(SolarisIde_Impl::VerseCurrentFNVersion),
			._MaxNumPersistentVars = Settings.MaxNumPersistentVars,
			._MaxNumConcreteEntitlementSubclasses = Settings.MaxNumConcreteEntitlementSubclasses,
			._LinkType = Settings.LinkSettings,
			._Dialect = Dialect,
			._bSemanticAnalysisOnly = Settings.bSemanticAnalysisOnly,
			._bGenerateDigests = Settings.bGenerateDigests && !Settings.bSemanticAnalysisOnly,
			._bGenerateCode = Settings.bGenerateCode && !Settings.bSemanticAnalysisOnly,
			._bGenerateAutoRTFMBytecode = Settings.bGenerateAutoRTFMBytecode && Dialect != uLang::EVerseDialect::BPVerse,
			._bUObjectLeniency = Settings.bUObjectLeniency,
			._bGenerateDebugData = Settings.bGenerateDebugData,
			._bQualifyIdentifiers = Settings.bQualifyIdentifiers || bQualifyIdentifiers,
			._bPrintQualifiedCode = Settings.bPrintQualifiedCode || bPrintQualifiedCode,
			._bVerbose = Settings.bVerbose
		};
		
		const uLang::SBuildResults BuildResults = BuildManager->Build(BuildParams, Diagnostics);
		bSuccess = !BuildResults.HasFailure() && (BuildResults._CompilerResult != uLang::ECompilerResult::Compile_NoOp);
		if (bSuccess)
		{
			const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();

			BackendRevision = BuildManager->GetProgramContext()._Program->GetRevision();

			// Set the fingerprints for the packages in our project to note the last successful 
			// build's fingerprints to compare against the next time we compile.
			if (UseFingerprintsValue && !BuildParams._bSemanticAnalysisOnly)
			{
				checkf((BuildParams._bGenerateCode && BuildParams._bGenerateDigests) || BuildParams._bGenerateDigests, TEXT("It is not expected to only generate code and not also generate digests."));
				SetLastBuildFingerprintsForProject(SourceProject, BuildParams);
			}

			// Also update the cached package dependencies at this point since the build has the most up-to-date information.
			// We can only really do this when the build is performed, since we're calculating the dependencies based on the
			// actual dependencies used in the source text (and we find that by traversing the AST).
			if (EnumHasAnyFlags(Config.Flags, ESolIdeFlags::WithAssetUsage))
			{
				UpdateUsedAssetDependencies();
			}
			UpdateUsedPluginDependencies();
			UpdateExportedMetadata();
			UpdatePersistentWeakMaps();
			// In step with the fingerprints above: a package is only ever skipped on a build that cached it.
			UpdateCachedBuildDiagnostics(*Diagnostics);
			UpdateCachedBuildStatistics(*Diagnostics);
		}
		UpdateVersePathRegistry(bSuccess);

// Temporarily disabled until we have decided on an ABI for Verse
#if 0 && WITH_EDITORONLY_DATA && (!defined(VALKYRIE_GENERAL_PUBLIC) || !VALKYRIE_GENERAL_PUBLIC)
		// If we reached the code generation phase, swap out the "official" source project
		if (TargetRuntime && (BuildResults._CompilerResult & uLang::ECompilerResult::Compile_RanCodeGenPass) != uLang::ECompilerResult(0))
		{
			// In editor and cooker, store the source project to be cooked
			(*TargetRuntime)->SetSourceProject(BuildManager->GetSourceProject());
		}
#endif

		verse::FExecutionContext::SetBlockExecution(bVerseWasBlocked);

#if DO_CHECK
		LogPackages();
#endif
	}
	return bSuccess;
}

TSharedRef<IVplHost> FSolarisIde::MakeVplFromDataSource(TSharedRef<ISolIdeDataSource> InDataSource)
{	
	TSharedRef<FSolIdeDataSource> DataSource = Solaris_Private::ResolveIdeDataSource(InDataSource);
	return IULangVplModule::Get().MakeVplWidget(DataSource);
}

void FSolarisIde::ReleaseCompilationArtifacts()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::ReleaseCompilationArtifacts);

	if (BuildManager)
	{
		BuildManager->ReleaseCompilationArtifacts();
	}
}

void FSolarisIde::SetLastBuildFingerprintsForProject(const uLang::TSRef<uLang::CSourceProject>& SourceProject, const uLang::SBuildParams& BuildParams)
{
	for (int32 Index = 0; Index < SourceProject->_Packages.Num(); ++Index)
	{
		uLang::CSourcePackage& Package = *SourceProject->_Packages[Index]._Package;

		const uLang::FSolFingerprint& PackageFingerprint = Package.GetFingerprint();
		if (PackageFingerprint == uLang::FSolFingerprint::Zero)
		{
			continue;
		}

		FName PackageName(*Package.GetName());
		(*TargetRuntime)->SetLastBuildFingerprint(PackageName, PackageFingerprint, BuildParams);
	}
}

void FSolarisIde::UpdateVersePathRegistry(bool bBuildSuccess)
{
	using namespace UE::VersePathRegistry;
	if (!VersePathInjection)
	{
		return;
	}

	if (bBuildSuccess)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::UpdateVersePathRegistry);

		FRegistryEvents Events;
		FVersePathRegistry& Registry = FVersePathRegistry::Get();
		for (FRegistryBuilder& RegistryBuilder : VersePathInjection->PackageRegistryBuilders)
		{
			// Before appending, add any prefabs that were imported. Since we are past linking, all imported prefabs should be in memory now.
			VersePathInjection->PopulatePrefabRegistry(RegistryBuilder);

			// Refresh the payload created during FVersePathInjection::Ingest with the now prefab-inclusive builder so its
			// committed paths cover every registered path. Prefab paths are appended with append-stable indices, so the
			// indices codegen already stamped onto the VM objects stay valid.
			UVersePathRegistryPayload* Payload = Registry.FindCompilationPayload(RegistryBuilder.GetPackageName());
			if (!Payload)
			{
				continue;
			}
			// While we may have a builder already (or even set this builder before) set it again since we may have extended the builder 
			// with more paths after calling PopulatePrefabRegistry.
			Payload->SetBuilder(RegistryBuilder);

			// Unless we are going to be saving our payloads, we are done
			if (!(IsRunningCookCommandlet() || IsRunningCookOnTheFly()))
			{
				continue;
			}

			// Find the _Verse (or _Verse/Assets) UPackage to outer our payload to. Now that codegen has produced the
			// _Verse UPackage, re-outer the payload into it and mark it saveable so it serializes with the cooked package.
			if (UPackage* VerseUPackage = FindPackage(nullptr /*Outer*/, *RegistryBuilder.GetPackageName().ToString()))
			{
				const ERenameFlags RenameFlags = REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty;
				if (UVersePathRegistryPayload* ExistingPayload = FindObject<UVersePathRegistryPayload>(VerseUPackage, UVersePathRegistryPayload::PayloadObjectName))
				{
					UE_CLOGF(ExistingPayload->HasAnyFlags(RF_WasLoaded), LogSolarisIde, Warning,
						"Replacing the VersePaths for loaded payload '%ls'. It is unexpected to be compiling the source for an already loaded verse package.",
						*ExistingPayload->GetPathName());

					// Move any existing payload we compiled to the side as we are replacing it.
					ExistingPayload->Rename(nullptr/*NewName*/, GetTransientPackage(), RenameFlags);
					ExistingPayload->ClearFlags(RF_Standalone|RF_WasLoaded);
				}
				Payload->Rename(UVersePathRegistryPayload::PayloadObjectName, VerseUPackage, RenameFlags);
				Payload->SetFlags(RF_Public);
				Payload->SetFlags(RF_Standalone);
			}
		}

		Registry.RegisterPackagePaths(VersePathInjection->PackageRegistryBuilders, &Events);
	}

	// Always empty the injection
	VersePathInjection->Empty();
}

void FSolarisIde::UpdateUsedPluginDependencies()
{
	if (!(Config.Flags & ESolIdeFlags::WithPackageUsage))
	{
		return;
	}

	const uLang::TUPtr<uLang::SPackageUsage>& PackageUsage = BuildManager->GetPackageUsage();
	if (!PackageUsage.IsValid())
	{
		UE_LOGF(LogSolarisIde, Log, "Failed to gather Verse plugin-level dependencies - the most recent Verse build did not produce the dependency graph.");
		return;
	}

	TSharedPtr<ISolarisRuntime> SolarisRuntime = GetRuntime();
	// NOTE: (yiliang.siew) We want to only update dependencies for packages that were previously compiled as source.
	const uLang::TArray<uLang::CSourceProject::SPackage>& ProjectPackages = BuildManager->GetSourceProject()->_Packages;
	::TSet<FName> SourcePackages;
	SourcePackages.Reserve(ProjectPackages.Num());
	for (const uLang::CSourceProject::SPackage& Package : ProjectPackages)
	{
		if (Package._Package->GetSettings()._Role == uLang::EPackageRole::Source)
		{
			const uLang::CUTF8String PackageName = Package._Package->GetName();
			SourcePackages.Add(FULangConversionUtils::ULangStrToFName(PackageName));
		}
	}
	if (ensureMsgf(SolarisRuntime, TEXT("No valid Verse - UE runtime available!")))
	{
		for (const uLang::SPackageUsageEntry& Entry : PackageUsage->_Packages)
		{
			const FString PackageName = FULangConversionUtils::ULangStrToFString(Entry._PackageName);
			const FName PackageFName = FName{PackageName};
			
			if (!SourcePackages.Contains(PackageFName))
			{
				continue;
			}

			// Only include dependencies on content packages, because we're assuming that other package types already
			// have their dependencies "baked in" - they must have been already specified in the `.uplugin` files
			// either previously-determined-and-staged or from the VNI plugins themselves.
			if (Verse::FPackageName::GetPackageType(*PackageName) != EVersePackageType::Content)
			{
				continue;
			}

			const FString PluginName = Verse::FPackageName::GetMountPointName(*PackageName);
			TArray<FName> UsedPluginDependencies;
			UsedPluginDependencies.Reserve(Entry._UsedDependencies.Num());
			for (const uLang::CUTF8String& UsedDependency : Entry._UsedDependencies)
			{
				const FString UsedDependencyName = FULangConversionUtils::ULangStrToFString(UsedDependency);
				const EVersePackageType UsedDependencyPackageType = Verse::FPackageName::GetPackageType(*UsedDependencyName);
				if (UsedDependencyPackageType == uLang::Cases<EVersePackageType::Content, EVersePackageType::VNI>)
				{
					UsedPluginDependencies.Emplace(Verse::FPackageName::GetMountPointName(*UsedDependencyName));
				}
				else if (UsedDependencyPackageType == EVersePackageType::Assets)
				{
					const FString MountPointName = Verse::FPackageName::GetMountPointName(*UsedDependencyName);
					// A plugin may not be dependent on itself.
					if (MountPointName != PluginName)
					{
						UsedPluginDependencies.Emplace(MountPointName);
					}
				}
			}
			SolarisRuntime->SetPackagePluginDependencies(PackageFName, UsedPluginDependencies);
		}
	}
}

bool FSolarisIde::GetUsedPluginDependencies(TMap<FString, TArray<FName>>& OutDependencyMap)
{
	if (ensureMsgf(TargetRuntime, TEXT("No valid Verse-UE runtime available!")))
	{
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		OutDependencyMap.Reserve(SourceProject->_Packages.Num());
		ISolarisRuntime& SolarisRuntime = *GetRuntime();
		for (int32 Index = 0; Index < SourceProject->_Packages.Num(); ++Index)
		{
			uLang::CSourcePackage& Package = *SourceProject->_Packages[Index]._Package;
			const FName PackageName(*Package.GetName());
			const FString PackageNameString = PackageName.ToString();
			TArray<FName>& PluginDependencies = OutDependencyMap.FindOrAdd(PackageNameString);
			if (!(*TargetRuntime)->GetPackagePluginDependencies(PackageName, PluginDependencies))
			{
				UE_LOGF(LogSolarisIde, Verbose, "No other plugin dependencies were found for the package: %ls.", *PackageName.ToString());
			}
		}
		return true;
	}
	else
	{
		return false;
	}
}

void FSolarisIde::UpdateUsedAssetDependencies()
{
	if (!EnumHasAnyFlags(Config.Flags, ESolIdeFlags::WithAssetUsage))	
	{
		// TODO: (yiliang.siew) Long-term we should just get rid of the `WithAssetUsage` flag and just have a function to explicitly update the asset dependencies
		// in the slow-but-acceptable paths.
		UE_LOGF(LogSolarisIde, Warning, "Updating the used asset dependencies from Verse was requested, but the IDE configuration was not set appropriately!");
		return;
	}
	LLM_SCOPE_BYTAG(SolarisIde_AssetUsage);
	UE_LOGF(LogSolarisIde, Verbose, "Updating the used asset dependencies for the current Verse project...");

	if (ensureMsgf(TargetRuntime, TEXT("No valid Verse-UE runtime available!")))
	{
		// For all source packages that were just compiled, we want to do two things:
		// - Store the verse path to asset exports for asset packages 
		// - Store the asset dependencies for non-asset packages
		// 
		// The next time we compile we will refer to the asset exports to see which assets to depend without 
		// recompiling the asset package. The stored asset dependencies are used to ensure we still know 
		// which assets the project depends on even if we didn't recompile an already compiled package
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		for (int32 Index = 0; Index < SourceProject->_Packages.Num(); ++Index)
		{
			const uLang::CSourcePackage& Package = *SourceProject->_Packages[Index]._Package;
			if (Package.GetSettings()._Role != uLang::EPackageRole::Source)
			{
				continue;
			}
			const FName PackageFName = FULangConversionUtils::ULangStrToFName(Package.GetName());
			const EVersePackageType PackageType = Verse::FPackageName::GetPackageType((const UTF8CHAR*)Package.GetName().AsUTF8());
			const FVersePathAssetPathMap* VersePathToAssetPaths = AssetUsageInjection.GetValue()->PackageToUsedAssets.Find(Package.GetName());
			// Even if we don't have any VersePathToAssetPaths, store the result since the last build might have had a 
			// value and some source change has now cleared it.
			(*TargetRuntime)->SetAssetPackageExports(PackageFName, VersePathToAssetPaths ? *VersePathToAssetPaths : FVersePathAssetPathMap{});

			// Persist the per-definition direct-deps graph (direct assets + edges)
			const FVersePathDepsMap* VersePathDepsGraph = AssetUsageInjection.GetValue()->PackageToDepsGraph.Find(Package.GetName());
			(*TargetRuntime)->SetAssetGraph(PackageFName, VersePathDepsGraph ? *VersePathDepsGraph : FVersePathDepsMap{});

			if (PackageType != EVersePackageType::Assets)
			{
				// Flatten the asset dependencies before storing
				TSet<FName> UsedAssets;
				if (VersePathToAssetPaths)
				{
					for (const TPair<uLang::CUTF8String, TSet<FName>>& Pair : *VersePathToAssetPaths)
					{
						UsedAssets.Append(Pair.Value);
					}
				}
				(*TargetRuntime)->SetPackageAssetDependencies(PackageFName, UsedAssets.Array());
			}

			if (Verse::bProcessPreloadAttributes)
			{
				// Check for references to exposed preloads
				if (TSet<FPrimaryAssetId>* PreloadIds = AssetUsageInjection.GetValue()->PackageToPreloadAssetDependencies.Find(Package.GetName()))
				{
					(*TargetRuntime)->SetPackagePreloadDependencies(PackageFName, *PreloadIds);
				}
			}
		}
	}
}

void FSolarisIde::UpdateExportedMetadata()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::UpdateExportedMetadata);

	if (!EnumHasAnyFlags(Config.Flags, ESolIdeFlags::WithVerseExportMetadata))
	{
		return;
	}

	if (ensureMsgf(this->VerseExportMetadataInjection.IsSet(), TEXT("The Verse `export_metadata` injection was expected to be initialized!")))
	{
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		const TMap<FName, uLang::TArray<uLang::SExportedMetadata>>& CachedMetadata = VerseExportMetadataInjection.GetValue()->PackageToExportedMetadata;
		// Only update the cache for source packages that were just compiled; for packages that we didn't recompile
		// (because they were already compiled before) we want to preserve the information we already retrieved when
		// compiling them as source previously.
		for (const uLang::CSourceProject::SPackage& Package : SourceProject->_Packages)
		{
			if (Package._Package->GetSettings()._Role != uLang::EPackageRole::Source)
			{
				continue;
			}
			const FName PackageName = FULangConversionUtils::ULangStrToFName(Package._Package->GetName());
			const uLang::TArray<uLang::SExportedMetadata>* Entries = CachedMetadata.Find(PackageName);
			(*TargetRuntime)->SetPackageExportedMetadata(PackageName, Entries ? *Entries : uLang::TArray<uLang::SExportedMetadata>{});
		}
		// NOTE: (yiliang.siew) Now that we've copied the local-build cache to the persistent CPR cache, we don't need to keep holding the information in the injection.
		VerseExportMetadataInjection.GetValue()->PackageToExportedMetadata.Empty();
	}
}

void FSolarisIde::UpdatePersistentWeakMaps()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::UpdatePersistentWeakMaps);

	if (!ensureMsgf(TargetRuntime, TEXT("No valid Verse-UE runtime available!")) || !BuildManager.IsValid())
	{
		return;
	}

	// The program the build just ran with, which is not necessarily `SemProgram`: an incremental build can
	// swap in a fresh program, leaving the member with no AST project to walk.
	const uLang::TSRef<uLang::CSemanticProgram>& Program = BuildManager->GetProgramContext()._Program;
	if (!Program->_AstProject)
	{
		return;
	}

	auto ToFNames = [](const uLang::TArray<uLang::CUTF8String>& WeakMapPaths)
	{
		TArray<FName> Names;
		Names.Reserve(WeakMapPaths.Num());
		for (const uLang::CUTF8String& WeakMapPath : WeakMapPaths)
		{
			Names.Emplace(FULangConversionUtils::ULangStrToFName(WeakMapPath));
		}
		return Names;
	};

	// Only a package compiled as source declares weak maps. An incremental build marks everything it isn't
	// rebuilding as external, so those packages are skipped here and keep the entry recorded by the build that
	// last compiled them as source - that is what makes the registry's totals complete across incremental builds.
	// A module represented as a digest is always marked as external so a weak_map in such a module that is not
	// from a different package would be missed, this is currently unsupported.
	for (const uLang::CAstCompilationUnit* CompilationUnit : Program->_AstProject->OrderedCompilationUnits())
	{
		for (const uLang::CAstPackage* Package : CompilationUnit->Packages())
		{
			if (Package->_Role != uLang::EPackageRole::Source)
			{
				continue;
			}

			// Store the result even when empty, since the last build might have had a value and some source
			// change has now cleared it.
			(*TargetRuntime)->SetPackagePersistentWeakMaps(
				FULangConversionUtils::ULangStrToFName(Package->_Name),
				ToFNames(Package->_PersistentWeakMaps),
				ToFNames(Package->_PersistentExternalWriteWeakMaps));
		}
	}
}

void FSolarisIde::UpdateCachedBuildDiagnostics(const uLang::CDiagnostics& Diagnostics)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::UpdateCachedBuildDiagnostics);

	TMap<FName, TArray<FSolDiagnostic>> PackageDiagnostics;
	for (const uLang::CSourceProject::SPackage& Package : BuildManager->GetSourceProject()->_Packages)
	{
		if (Package._Package->GetSettings()._Role == uLang::EPackageRole::Source)
		{
			PackageDiagnostics.Add(FULangConversionUtils::ULangStrToFName(Package._Package->GetName()));
		}
	}

	for (const uLang::TSRef<uLang::SGlitch>& Glitch : Diagnostics.GetGlitches())
	{
		// The syntax node the glitch was raised on says which package it belongs to. Glitches without one
		// (project-level, link) belong to no single package, and every build reports those itself anyway.
		if (!Glitch->_Locus._VstIdentifier.IsValid())
		{
			continue;
		}

		const Verse::Vst::Package* VstPackage = Glitch->_Locus._VstIdentifier->GetParentOfType<Verse::Vst::Package>();
		if (!VstPackage)
		{
			continue;
		}

		if (TArray<FSolDiagnostic>* CachedDiagnostics = PackageDiagnostics.Find(FULangConversionUtils::ULangStrToFName(VstPackage->_Name)))
		{
			CachedDiagnostics->Add(SolBuildDiagnosticUtils::MakeSolDiagnosticFromGlitch(*Glitch));
		}
	}

	for (const TPair<FName, TArray<FSolDiagnostic>>& Pair : PackageDiagnostics)
	{
		(*TargetRuntime)->SetPackageBuildDiagnostics(Pair.Key, Pair.Value);
	}
}

bool FSolarisIde::GetPersistentWeakMaps(TMap<FString, TArray<FName>>& OutWeakMaps, TMap<FString, TArray<FName>>& OutExternalWriteWeakMaps)
{
	if (!ensureMsgf(TargetRuntime, TEXT("No valid Verse-UE runtime available!")) || !BuildManager.IsValid())
	{
		return false;
	}

	const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
	OutWeakMaps.Reserve(SourceProject->_Packages.Num());
	OutExternalWriteWeakMaps.Reserve(SourceProject->_Packages.Num());
	for (const uLang::CSourceProject::SPackage& Package : SourceProject->_Packages)
	{
		const FName PackageName = FULangConversionUtils::ULangStrToFName(Package._Package->GetName());
		const FString PackageNameString = PackageName.ToString();
		// Entries are added even for a package that declares none, so a caller can tell "declares none" from
		// "not in this project" by whether the key is present.
		TArray<FName>& WeakMaps = OutWeakMaps.FindOrAdd(PackageNameString);
		TArray<FName>& ExternalWriteWeakMaps = OutExternalWriteWeakMaps.FindOrAdd(PackageNameString);
		(*TargetRuntime)->GetPackagePersistentWeakMaps(PackageName, WeakMaps, ExternalWriteWeakMaps);
	}
	return true;
}

void FSolarisIde::UpdateCachedBuildStatistics(const uLang::CDiagnostics& Diagnostics)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FSolarisIde::UpdateCachedBuildStatistics);

	for (const uLang::CSourceProject::SPackage& Package : BuildManager->GetSourceProject()->_Packages)
	{
		// Only what this build compiled; a skipped package keeps its cached slice.
		if (Package._Package->GetSettings()._Role != uLang::EPackageRole::Source)
		{
			continue;
		}

		// Stored even when empty, so counts from deleted definitions stop being replayed.
		const uLang::CUTF8String& PackageName = Package._Package->GetName();
		const uLang::SBuildStatistics* PackageStatistics = Diagnostics.FindStatisticsForPackage(PackageName);
		(*TargetRuntime)->SetPackageBuildStatistics(
			FULangConversionUtils::ULangStrToFName(PackageName),
			PackageStatistics ? *PackageStatistics : uLang::SBuildStatistics{});
	}
}

bool FSolarisIde::GetUsedAssetDependencies(TMap<FString, TArray<FName>>& OutAssetDependencyMap)
{
	// TODO: (yiliang.siew) Need to account for if someone did a Verse build but didn't set the asset usage flag at the appropriate time.
	// and then this function runs - it'd give a misleading result.

	if (ensureMsgf(TargetRuntime, TEXT("No valid Verse-UE runtime available!")))
	{
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		OutAssetDependencyMap.Reserve(SourceProject->_Packages.Num());
		ISolarisRuntime& SolarisRuntime = *GetRuntime();
		for (int32 Index = 0; Index < SourceProject->_Packages.Num(); ++Index)
		{
			uLang::CSourcePackage& Package = *SourceProject->_Packages[Index]._Package;
			const FName PackageName(*Package.GetName());
			const FString PackageNameString = PackageName.ToString();
			TArray<FName>& AssetDependencies = OutAssetDependencyMap.FindOrAdd(PackageNameString);
			if (!(*TargetRuntime)->GetPackageAssetDependencies(PackageName, AssetDependencies))
			{
				UE_LOGF(LogSolarisIde, Verbose, "No asset-level dependencies were found for the package: %ls.", *PackageName.ToString());
			}
		}
		return true;
	}
	else
	{
		return false;
	}
}

uLang::TSRef<uLang::CProgramBuildManager> FSolarisIde::GetBuildManagerRef() const
{
	return BuildManager.AsRef();
}

uLang::CUTF8StringView FSolarisIde::GetVersePath() const
{
	return Config.VersePath;
}

uint32 FSolarisIde::GetVerseUploadedAtFNVersion()
{
	return static_cast<uint32>(SolarisIde_Impl::VerseUploadedAtFNVersion);
}

void FSolarisIde::EnsureDataSourcePackageExists()
{
	// For testing: if DataSourcePackageDir was supplied, pre-create the package as an in-memory
	// CSourceDataPackage rooted at DataSourcePackageDir before the FindOrAdd below.
	// This effectively roots our data-source snippets at that path.
	if (!Config.DataSourcePackageDir.IsEmpty())
	{
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		if (SourceProject->FindPackage(ISolIdeDataSource::DefaultDataSourceName, GetVersePath()) == nullptr)
		{
			uLang::CSourcePackage::SSettings Settings;
			Settings._VersePath = GetVersePath();
			SourceProject->_Packages.Add({
				._Package = uLang::TSRef<uLang::CSourceDataPackage>::New(ISolIdeDataSource::DefaultDataSourceName, Config.DataSourcePackageDir, Settings)
			});
		}
	}

	// Create the package for data sources
	const uLang::CSourceProject::SPackage& Package = BuildManager->FindOrAddSourcePackage(ISolIdeDataSource::DefaultDataSourceName, GetVersePath());
	Package._Package->SetVerseScope(Config.VerseScope);
	Package._Package->SetVerseVersion(Config.VerseVersion);
	Package._Package->SetAllowExperimental(Config.bAllowExperimental);
	if (Package._Package->GetSettings()._DependencyPackages.IsEmpty())
	{
		// Make the new package dependent on all packages in our source project
		const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();
		uLang::TArray<uLang::CUTF8String> DataSourceDependencyPackageNames;
		DataSourceDependencyPackageNames.Reserve(SourceProject->_Packages.Num());
		for (const uLang::CSourceProject::SPackage& DependencyPackage : SourceProject->_Packages)
		{
			if (&DependencyPackage != &Package)
			{
				DataSourceDependencyPackageNames.Add(DependencyPackage._Package->GetName());
			}
		}
		Package._Package->SetDependencyPackages(MoveTemp(DataSourceDependencyPackageNames));
	}
}

#if DO_CHECK
void FSolarisIde::LogPackages() const
{
	const uLang::TSRef<uLang::CSourceProject>& SourceProject = BuildManager->GetSourceProject();

	TStringBuilder<0> PackageString;
	const TCHAR* Separator = TEXT("");
	for (const uLang::CSourceProject::SPackage& Package : SourceProject->_Packages)
	{
		const FString PackageName = FULangConversionUtils::ULangStrToFString(Package._Package->GetName());
		PackageString.Appendf(TEXT("%s%s (%s -> %d objs)"),
			Separator,
			*PackageName,
			Package._Package->GetSettings()._Role == uLang::EPackageRole::External
				? TEXT("ext") 
				: Package._Package->GetSettings()._Role == uLang::EPackageRole::Source 
					? TEXT("src")
					: TEXT("cc"),
			TargetRuntime ? (*TargetRuntime)->GetNumGeneratedTypesForPackage(*PackageName) : 0);

		Separator = TEXT(", ");
	}

	UE_LOGF(LogSolarisIde, Verbose, "Project %ls: %ls", *FULangConversionUtils::ULangStrToFString(SourceProject->GetName()), *PackageString);
}
#endif

/* SolarisPImplUtils
 *****************************************************************************/

TSharedRef<IVplIde> Solaris_Private::GetVplIdeFromSolIde(const TSharedRef<ISolarisIde>& Environment)
{
	FSolarisIde& AsSolEnvironment = (FSolarisIde&)Environment.Get();
	return AsSolEnvironment.AsShared();
}

#endif // WITH_VERSE_COMPILER
