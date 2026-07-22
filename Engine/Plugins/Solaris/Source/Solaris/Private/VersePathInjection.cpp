// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePathInjection.h"
#include "Containers/Array.h"
#include "HAL/IConsoleManager.h"
#include "ISolarisModule.h"
#include "Logging/LogMacros.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMPackageName.h"
#include "VerseVM/VVMPackageTypes.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/TypeAlias.h"
#include "ULangUEUtils.h"

static bool GEnableVersePathRegistryPopulation = false;
static FAutoConsoleVariableRef CVarEnableVersePathRegistryPopulation(
	TEXT("Verse.EnableVersePathRegistryPopulation"),
	GEnableVersePathRegistryPopulation,
	TEXT("Enables Solaris compilation to populate the Verse Path Registry."),
	ECVF_Default
);

static bool GVersePathRegistryIngestExternalPackages = false;
static FAutoConsoleVariableRef CVarVersePathRegistryIngestExternalPackages(
	TEXT("Verse.VersePathRegistryIngestExternalPackages"),
	GVersePathRegistryIngestExternalPackages,
	TEXT("Requires Verse.EnableVersePathRegistryPopulation. Removes the Source-role restriction in the "
		 "Verse Path Registry ingest so every package in the semantic program (precompiled VNI, cooked "
		 "content, and other digest-built packages) is scanned each build and the registry mirrors what "
		 "the compiler currently sees. Experimental bridge until cook-time VPR serialization."),
	ECVF_Default
);

static bool IsDefinitionFromPackage(const uLang::CAstPackage& Package, const uLang::CDefinition& Definition)
{
	using namespace uLang;
	if (const CModule* Module = Definition.AsNullable<CModule>())
	{
		// Check if we have a module part that is from our package. If so treat it as 
		// if the definition is from this package and the path registry will handle 
		// the shared definition tracking.
		for (const CModulePart* Part : Module->GetParts())
		{
			const CAstPackage* DefinitionPackage = Part->GetPackage();
			if (DefinitionPackage && DefinitionPackage == &Package)
			{
				return true;
			}
		}
		return false;
	}
	else
	{
		const CAstPackage* DefinitionPackage = Definition._EnclosingScope.GetPackage();
		if (!DefinitionPackage || DefinitionPackage != &Package)
		{
			return false;
		}
		return true;
	}
}

FVersePathVisitor::FVersePathVisitor(const uLang::TSRef<uLang::CSemanticProgram>& InSemanticProgram,
	TSet<TPair<FString,FString>>& InClassToImportedClassPath, UE::VersePathRegistry::FRegistryBuilder& InRegistryBuilder)
	: SemanticProgram(InSemanticProgram)
	, ClassToImportedClassPath(InClassToImportedClassPath)
	, RegistryBuilder(InRegistryBuilder)
{
}

void FVersePathVisitor::VisitElement(uLang::CAstNode& AstNode)
{
	using namespace uLang;
	const uint32 Hash = GetTypeHash(&AstNode);
	if (VisitedNodes.ContainsByHash(Hash, &AstNode))
	{
		return;
	}
	VisitedNodes.AddByHash(Hash, &AstNode);

	bool bVisitChildren = true;
	const EAstNodeType NodeType = AstNode.GetNodeType();
	switch (NodeType)
	{
		case uLang::EAstNodeType::Definition_Module:
		{
			const uLang::CExprModuleDefinition& ExprModuleDefinition = static_cast<const uLang::CExprModuleDefinition&>(AstNode);
			const CModule* Module = ExprModuleDefinition._SemanticModule->GetModule();
			const bool bIsLocalDefinition = Module->GetImplicitQualifier().IsLocal();
			bVisitChildren = !bIsLocalDefinition && IsDefinitionFromPackage(*VisitedPackage, *Module);
			if (!bIsLocalDefinition)
			{
				ProcessModule(Module);
			}
			break;
		}
		case uLang::EAstNodeType::Definition_Class:
		{
			const uLang::CExprClassDefinition& ExprClassDefinition = static_cast<const uLang::CExprClassDefinition&>(AstNode);
			const CClass& Class = ExprClassDefinition._Class;
			const bool bIsLocalDefinition = Class.GetImplicitQualifier().IsLocal();
			bVisitChildren = !bIsLocalDefinition && IsDefinitionFromPackage(*VisitedPackage, Class);
			if (!bIsLocalDefinition)
			{
				ProcessClass(&Class);
			}
			break;
		}
		case uLang::EAstNodeType::Definition_Data:
		{
			const uLang::CExprDataDefinition& ExprDataDefinition = static_cast<const uLang::CExprDataDefinition&>(AstNode);
			const CDataDefinition* DataDefinition = ExprDataDefinition._DataMember;
			const bool bIsLocalDefinition = DataDefinition->GetImplicitQualifier().IsLocal();
			if (!bIsLocalDefinition)
			{
				ProcessData(DataDefinition);
			}
			// No need to visit data children since they can't have verse paths
			bVisitChildren = false;
			break;
		}
		case uLang::EAstNodeType::Definition_Function:
		{
			const uLang::CExprFunctionDefinition& ExprFunctionDefinition = static_cast<const uLang::CExprFunctionDefinition&>(AstNode);
			const CFunction* Function = ExprFunctionDefinition._Function;
			const bool bIsLocalDefinition = 
				// If it's explicitly `(local:)`-qualified
				(Function->_Qualifier._Type == SQualifier::EType::Local) || 
				// Anything within a function local-scope and which isn't explicitly-qualified is implicitly `(local:)`.
				(Function->_Qualifier._Type == SQualifier::EType::Unknown && Function->_EnclosingScope.GetScopeOfKind(CScope::EKind::Function) != nullptr);

			if (!bIsLocalDefinition)
			{
				ProcessFunction(Function);

				// Parametric types are represented as functions so we need to process the underlying type when
				// dealing with those to ensure we record the path for the type other type
				if (const uLang::CExprClassDefinition* SemanticClass = Function->GetBodyClassDefinitionIr())
				{
					const CClass* Def = static_cast<const CClass*>(SemanticClass->_Class.Definition());
					ProcessClass(Def);
				}
			}

			// No need to visit function children since we handle the only case where they have children we care about above
			bVisitChildren = false;
			break;
		}
		case uLang::EAstNodeType::Definition_TypeAlias:
		{
			const uLang::CExprTypeAliasDefinition& ExprTypeAliasDefinition = static_cast<const uLang::CExprTypeAliasDefinition&>(AstNode);
			const CTypeAlias* TypeAlias = ExprTypeAliasDefinition._TypeAlias;
			const bool bIsLocalDefinition = TypeAlias->GetImplicitQualifier().IsLocal();
			bVisitChildren = !bIsLocalDefinition && IsDefinitionFromPackage(*VisitedPackage, *TypeAlias);
			if (!bIsLocalDefinition)
			{
				ProcessTypeAlias(TypeAlias);
			}
			break;
		}
	}

	if (bVisitChildren)
	{
		AstNode.VisitChildren(*this);
	}
}

FString FVersePathVisitor::ProcessModule(const uLang::CModule* Module)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	check(Module);

	FString ScopePath = FULangConversionUtils::ULangStrToFString(Module->GetScopePath('/', CScope::EPathMode::PrefixSeparator));
	if (RegistryBuilder.Contains(ScopePath))
	{
		return ScopePath;
	}
	
	FRegistryBuilder::FPathDesc PathDesc;
	SetAccessLevel(Module->DerivedAccessLevel(), PathDesc.ReadAccess, PathDesc.ReadScopeAccessPaths);
	PathDesc.Path = MoveTemp(ScopePath);
	PathDesc.Kind = EPathKind::Module;
	PathDesc.ClassSuper.Empty();
	PathDesc.Flags = EFlags::None;

	CScope* EnclosingScope = &Module->_EnclosingScope;
	PathDesc.Parent = GetEnclosingScopePath(EnclosingScope);

	bool bResult = RegistryBuilder.RegisterPath(PathDesc);
	check(bResult);

	return PathDesc.Path;
}

FString FVersePathVisitor::ProcessClass(const uLang::CClass* Class)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	check(Class);

	const bool bIsInterface = Class->IsInterface();
	const CClass* ClassDefinition = Class->_Generalized;
	FString ScopePath = FULangConversionUtils::ULangStrToFString(Class->GetScopePath('/', CScope::EPathMode::PrefixSeparator));
	if (RegistryBuilder.Contains(ScopePath) || !IsDefinitionFromPackage(*VisitedPackage, *ClassDefinition))
	{
		return ScopePath;
	}

	::TArray<FString> SuperInterfacePaths;
	for (const CClass* SuperInterface : Class->_SuperInterfaces)
	{
		const CAstNode* SuperInterfaceNode = SuperInterface->GetAstNode();
		const uint32 Hash = GetTypeHash(SuperInterfaceNode);
		bool bAlreadySetInterface = VisitedNodes.ContainsByHash(Hash, SuperInterfaceNode);
		if (!bAlreadySetInterface)
		{
			VisitedNodes.AddByHash(Hash, SuperInterfaceNode);
		}

		// Since verse lets users define types in any order, 
		// we can't be certain if we have seen the type yet
		FString SuperInterfacePath = ProcessClass(SuperInterface);
		check(!SuperInterfacePath.IsEmpty());
		SuperInterfacePaths.Add(SuperInterfacePath);
	}

	FString SuperPath;
	if (Class->_Superclass)
	{
		const CAstNode* SuperNode = Class->_Superclass->Definition()->GetAstNode();
		const uint32 Hash = GetTypeHash(SuperNode);
		bool bAlreadySetSuper = VisitedNodes.ContainsByHash(Hash, SuperNode);
		if (!bAlreadySetSuper)
		{
			VisitedNodes.AddByHash(Hash, SuperNode);
		}
		// Since verse lets users define types in any order, 
		// we can't be certain if we have seen the type yet
		SuperPath = ProcessClass(Class->_Superclass);
		check(!SuperPath.IsEmpty());
	}

	FRegistryBuilder::FPathDesc PathDesc;
	SetAccessLevel(ClassDefinition->DerivedAccessLevel(), PathDesc.ReadAccess, PathDesc.ReadScopeAccessPaths);
	if (!bIsInterface)
	{
		SetAccessLevel(ClassDefinition->DerivedConstructorAccessLevel(), PathDesc.ConstructorAccess, PathDesc.ConstructorScopeAccessPaths);
	}
	PathDesc.Path = MoveTemp(ScopePath);
	PathDesc.Kind = bIsInterface ? EPathKind::Interface : EPathKind::Class;
	PathDesc.ClassSuper = SuperPath;
	PathDesc.Interfaces = MoveTemp(SuperInterfacePaths);
	PathDesc.Flags = EFlags::None;
	if (!bIsInterface && Class->IsAbstract())
	{
		PathDesc.Flags |= EFlags::Abstract;
	}
	PathDesc.Parent = GetEnclosingDefinitionPath(ClassDefinition);
	check(!PathDesc.Parent.IsEmpty());

	bool bResult = RegistryBuilder.RegisterPath(PathDesc);
	check(bResult);

	// If this class has an import_as attribute enqueue a scan of that import as we likely need to generate verse paths for it
	if (!bIsInterface)
	{
		uLang::TOptional<uLang::CUTF8String> MaybeImportPath = ClassDefinition->GetAttributes().GetAttributeTextValue(SemanticProgram->_import_as_attribute.Get(), *SemanticProgram);
		if (MaybeImportPath)
		{
			// We only care about generated classes since these will likely be prefabs
			if (MaybeImportPath->ToStringView().EndsWith("_C"))
			{
				::TPair<FString, FString> ImportPair{ PathDesc.Path, FULangConversionUtils::ULangStrToFString(*MaybeImportPath) };
				const uint32 Hash = GetTypeHash(ImportPair);
				if (!ClassToImportedClassPath.ContainsByHash(Hash, ImportPair))
				{
					ClassToImportedClassPath.AddByHash(Hash, MoveTemp(ImportPair));
				}
			}
		}
	}

	return PathDesc.Path;
}

FString FVersePathVisitor::ProcessFunction(const uLang::CFunction* Function)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	check(Function);

	const bool bIsLocalDefinition =
		// If it's explicitly `(local:)`-qualified
		(Function->_Qualifier._Type == SQualifier::EType::Local) ||
		// Anything within a function local-scope and which isn't explicitly-qualified is implicitly `(local:)`.
		(Function->_Qualifier._Type == SQualifier::EType::Unknown && Function->_EnclosingScope.GetScopeOfKind(CScope::EKind::Function) != nullptr);
	if (bIsLocalDefinition)
	{
		return {};
	}

	FString FunctionParent = GetEnclosingDefinitionPath(Function);
	if (FunctionParent.IsEmpty())
	{
		return {};
	}

	// Hack: To work around issues with function paths overlapping overloads as well as other types (in the case of loose functions)
	// we capture the fully qualified decorated name and use that in the registry as our path key.
	//FString ScopePath = FULangConversionUtils::ULangStrToFString(*Function->GetScopePath('/', CScope::EPathMode::PrefixSeparator));

	// Hack: if the function is async, GetDecoratedName doesn't append the path for the type (solaris internal impl detail) so we do that here first
	TStringBuilder<256> StringBuilder;
	bool bIsAsync = (Function->_Signature.GetFunctionType() != nullptr) && Function->_Signature.GetEffects()[EEffect::suspends];
	if (bIsAsync)
	{
		StringBuilder.Append(FULangConversionUtils::ULangStrToFString(*Function->GetScopePath('/', CScope::EPathMode::PrefixSeparator)));
		int32 SlashPos = INDEX_NONE;
		StringBuilder.ToView().FindLastChar(TEXT('/'), SlashPos);
		if(SlashPos != INDEX_NONE)
		{
			// -1 to preserve the last slash separator
			StringBuilder.RemoveSuffix((StringBuilder.Len() - SlashPos) - 1);
		}
	}
	StringBuilder.Append(FULangConversionUtils::ULangStrToFString(Function->GetDecoratedName(uint16_t(EFunctionStringFlag::QualifiedVersion2))));
	FString ScopePath = StringBuilder.ToString();
	if (RegistryBuilder.Contains(ScopePath) || !IsDefinitionFromPackage(*VisitedPackage, *Function))
	{
		return ScopePath;
	}

	FRegistryBuilder::FPathDesc PathDesc;
	SetAccessLevel(Function->DerivedAccessLevel(), PathDesc.ReadAccess, PathDesc.ReadScopeAccessPaths);
	PathDesc.Path = MoveTemp(ScopePath);
	PathDesc.Kind = EPathKind::Function;
	PathDesc.Flags = EFlags::None;
	PathDesc.ClassSuper.Empty();
	PathDesc.Parent = MoveTemp(FunctionParent);
	check(!PathDesc.Parent.IsEmpty());

	bool bResult = RegistryBuilder.RegisterPath(PathDesc);
	check(bResult);

	return PathDesc.Path;
}

FString FVersePathVisitor::ProcessData(const uLang::CDataDefinition* DataDefinition)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	check(DataDefinition);

	FString ScopePath = FULangConversionUtils::ULangStrToFString(DataDefinition->GetScopePath('/', CScope::EPathMode::PrefixSeparator));
	if (RegistryBuilder.Contains(ScopePath) || !IsDefinitionFromPackage(*VisitedPackage, *DataDefinition))
	{
		return ScopePath;
	}

	FRegistryBuilder::FPathDesc PathDesc;
	PathDesc.Path = MoveTemp(ScopePath);
	PathDesc.Kind = EPathKind::Data;
	PathDesc.Flags = EFlags::None;
	PathDesc.ClassSuper.Empty();
	SetAccessLevel(DataDefinition->DerivedAccessLevel(), PathDesc.ReadAccess, PathDesc.ReadScopeAccessPaths);
	if (DataDefinition->IsVar())
	{
		PathDesc.Flags |= EFlags::Var;
		SetAccessLevel(DataDefinition->DerivedVarAccessLevel(), PathDesc.WriteAccess, PathDesc.WriteScopeAccessPaths);
	}
	PathDesc.Parent = GetEnclosingDefinitionPath(DataDefinition);
	check(!PathDesc.Parent.IsEmpty());
	
	bool bResult = RegistryBuilder.RegisterPath(PathDesc);
	check(bResult);

	return PathDesc.Path;
}

FString FVersePathVisitor::ProcessTypeAlias(const uLang::CTypeAlias* TypeAlias)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	check(TypeAlias);

	const CTypeType* TypeType = TypeAlias->GetTypeType();
	const CTypeBase* PositiveType = TypeType->PositiveType();
	const CNormalType& ConcreteType = PositiveType->GetNormalType();
	if (ConcreteType.GetKind() != uLang::ETypeKind::Class)
	{
		return {};
	}

	const CTypeAlias& TypeDefinition = PositiveType->AsAliasType()->GetDefinition();
	FString ScopePath = FULangConversionUtils::ULangStrToFString(TypeDefinition.GetPath(UTF8Char('/'), EPathMode::PrefixSeparator));
	if (RegistryBuilder.Contains(ScopePath) || !IsDefinitionFromPackage(*VisitedPackage, TypeDefinition))
	{
		return ScopePath;
	}

	const uLang::CClass* TargetClass = static_cast<const uLang::CClass*>(&ConcreteType);
	FString TargetPath = ProcessClass(TargetClass);
	check(!TargetPath.IsEmpty());

	FRegistryBuilder::FPathDesc PathDesc;
	SetAccessLevel(TypeDefinition.DerivedAccessLevel(), PathDesc.ReadAccess, PathDesc.ReadScopeAccessPaths);
	PathDesc.Path = MoveTemp(ScopePath);
	PathDesc.Kind = EPathKind::Alias;
	PathDesc.TypeAliasTarget = TargetPath;
	PathDesc.Flags = EFlags::None;
	PathDesc.Parent = GetEnclosingDefinitionPath(TypeAlias);
	check(!PathDesc.Parent.IsEmpty());
	
	bool bResult = RegistryBuilder.RegisterPath(PathDesc);
	check(bResult);

	return PathDesc.Path;
}

FString FVersePathVisitor::GetEnclosingScopePath(const uLang::CScope* Scope)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	auto GetDataScope = [](const CScope* Scope) -> const CLogicalScope*
		{
			for (const CScope* I = Scope; I; I = I->GetParentScope())
			{
				if (I->GetKind() == CScope::EKind::Class || I->GetKind() == CScope::EKind::Module)
				{
					return static_cast<const CLogicalScope*>(I);
				}
				else if (I->GetKind() == CScope::EKind::ModulePart)
				{
					I = static_cast<const CModulePart*>(I)->GetModule();
				}
			}
			return nullptr;
		};

	if (!Scope)
	{
		return {};
	}

	// Data are only defined in classes but we need to skip over snippets if there are any
	const CLogicalScope* EnclosingDefinition = GetDataScope(Scope);
	if (!EnclosingDefinition)
	{
		return {};
	}

	check(EnclosingDefinition->GetKind() == CScope::EKind::Class || EnclosingDefinition->GetKind() == CScope::EKind::Module || EnclosingDefinition->GetKind() == CScope::EKind::ModulePart);
	if (EnclosingDefinition->GetKind() == CScope::EKind::Class)
	{
		return ProcessClass(EnclosingDefinition->AsClass());
	}

	const CModule* Module;
	if (EnclosingDefinition->GetKind() == CScope::EKind::ModulePart)
	{
		const CModulePart* ModulePart = static_cast<const CModulePart*>(EnclosingDefinition->GetModulePart());
		Module = ModulePart->GetModule();
	}
	else
	{
		Module = static_cast<const CModule*>(EnclosingDefinition);
	}
	return ProcessModule(Module);
}

FString FVersePathVisitor::GetEnclosingDefinitionPath(const uLang::CDefinition* Definition)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;
	const CDefinition* EnclosingDefinition = Definition->GetEnclosingDefinition();
	if (EnclosingDefinition)
	{
		switch (EnclosingDefinition->GetKind())
		{
			case CDefinition::EKind::Module:
			{
				const CModule* Scope = static_cast<const CModule*>(EnclosingDefinition);
				return ProcessModule(Scope);
			}
			case CDefinition::EKind::Class:
			{
				return ProcessClass(static_cast<const CClass*>(EnclosingDefinition));
			}
			case CDefinition::EKind::Function:
			{
				const CFunction* Scope = static_cast<const CFunction*>(EnclosingDefinition);
				return ProcessFunction(Scope);
			}
			default:
			{
				// Missing use case
				checkNoEntry();
			}
		}
	}
	return {};
}

void FVersePathVisitor::SetAccessLevel(const uLang::SAccessLevel& AccessLevel, EVerseAccessLevel& OutAccess, ::TArray<FString>& OutScopeAccessPaths)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;

	switch (AccessLevel._Kind)
	{
		case SAccessLevel::EKind::Public:
			OutAccess = EVerseAccessLevel::Public;
			break;
		case SAccessLevel::EKind::Private:
			OutAccess = EVerseAccessLevel::Private;
			break;
		case SAccessLevel::EKind::Protected:
			OutAccess = EVerseAccessLevel::Protected;
			break;
		case SAccessLevel::EKind::Internal:
			OutAccess = EVerseAccessLevel::Internal;
			break;
		case SAccessLevel::EKind::EpicInternal:
			OutAccess = EVerseAccessLevel::EpicInternal;
			break;
		case SAccessLevel::EKind::Scoped:
		{
			OutAccess = EVerseAccessLevel::Scoped;
			for (const CScope* Scope : AccessLevel._Scopes)
			{
				FString ScopePath = GetEnclosingScopePath(Scope);
				check(!ScopePath.IsEmpty());
				OutScopeAccessPaths.Add(ScopePath);
			}
			break;
		}
	}
}

void FVersePathVisitor::SetPackage(const uLang::CAstPackage* Package)
{
	VisitedPackage = Package;
}

void FVersePathInjection::Empty()
{
	PackageNameToClassPathPairs.Empty();
	OrderedPackageRegistries.Empty();
}

bool FVersePathInjection::PopulatePrefabRegistry(UE::VersePathRegistry::FRegistryBuilder& OutPrefabRegistryBuilder)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;

	::TSet<::TPair<FString, FString>>* ClassToImportedClassPath = PackageNameToClassPathPairs.Find(OutPrefabRegistryBuilder.GetPackageName());
	if (!ClassToImportedClassPath || ClassToImportedClassPath->IsEmpty())
	{
		return false;
	}

	for (const ::TPair<FString, FString>& Pair : *ClassToImportedClassPath)
	{
		const FString& ClassScopePath = Pair.Key;
		const FString& ImportedClassPath = Pair.Value;

		// Imported paths should have been loaded by Solaris by this point so we assert if not as it means
		// this code needs updating. We don't want to silently issue loads if something changes in the future
		// as ideally we aren't loading all imported content during compilation in the first place.
		UStruct* Struct = FindObject<UStruct>(nullptr, ImportedClassPath);
		if (!Struct)
		{
			UE_LOG(LogTemp, Warning, TEXT("Expected imported class '%s' to be loaded during VPR population, but FindObject returned null. Skipping."), *ImportedClassPath);
			continue;
		}

		UClass* AsClass = Cast<UClass>(Struct);
		if (!AsClass)
		{
			continue;
		}
		if (ClassScopePath != AsClass->GetVersePath().ToString())
		{
			UE_LOG(LogTemp, Warning, TEXT("VersePath mismatch for '%s': expected '%s', got '%s'. Skipping."), *ImportedClassPath, *ClassScopePath, *AsClass->GetVersePath().ToString());
			continue;
		}

		FProperty* OwnedEntitiesProperty = AsClass->FindPropertyByName(FName("OwnedEntities"));
		FProperty* ComponentsProperty = AsClass->FindPropertyByName(FName("Components"));
		if (!OwnedEntitiesProperty || !ComponentsProperty)
		{
			// This class isn't a prefab so skip it before registering
			continue;
		}

		TStringBuilder<256> VersePathBuilder;
		VersePathBuilder.Append(ClassScopePath);
		int32 BasePathLen = VersePathBuilder.Len();

		const UObject* CDO = AsClass->GetDefaultObject(false);
		checkf(CDO, TEXT("We expect Class Default Objects for Prefabs to have already been created before we register paths for them."));
		if (FArrayProperty* OwnedEntitiesArray = CastField<FArrayProperty>(OwnedEntitiesProperty))
		{
			FObjectProperty* InnerProperty = CastFieldChecked<FObjectProperty>(OwnedEntitiesArray->Inner);
			FScriptArrayHelper ArrayHelper(OwnedEntitiesArray, OwnedEntitiesArray->ContainerPtrToValuePtr<void>(CDO));
			const int32 ArrayNum = ArrayHelper.Num();
			for (int32 Index = 0; Index < ArrayNum; ++Index)
			{
				UObject* Entity = InnerProperty->GetObjectPropertyValue(ArrayHelper.GetRawPtr(Index));
				VersePathBuilder.RemoveSuffix(VersePathBuilder.Len() - BasePathLen);
				VersePathBuilder.AppendChar(TEXT('/'));
				VersePathBuilder.Append(*Entity->GetName());

				FRegistryBuilder::FPathDesc EntityFieldDesc;
				EntityFieldDesc.Path = VersePathBuilder.ToView();
				EntityFieldDesc.Parent = ClassScopePath;
				EntityFieldDesc.Kind = EPathKind::Data;
				EntityFieldDesc.ReadAccess = EVerseAccessLevel::Internal; // Default. Need to look up tags for the actual permissions if any
				EntityFieldDesc.Flags = EFlags::None;
				OutPrefabRegistryBuilder.RegisterPath(EntityFieldDesc);
			}
		}

		if (FArrayProperty* ComponentsArray = CastField<FArrayProperty>(ComponentsProperty))
		{
			FObjectProperty* InnerProperty = CastFieldChecked<FObjectProperty>(ComponentsArray->Inner);
			FScriptArrayHelper ArrayHelper(ComponentsArray, ComponentsArray->ContainerPtrToValuePtr<void>(CDO));
			const int32 ArrayNum = ArrayHelper.Num();
			for (int32 Index = 0; Index < ArrayNum; ++Index)
			{
				UObject* Component = InnerProperty->GetObjectPropertyValue(ArrayHelper.GetRawPtr(Index));
				VersePathBuilder.RemoveSuffix(VersePathBuilder.Len() - BasePathLen);
				VersePathBuilder.AppendChar(TEXT('/'));
				VersePathBuilder.Append(*Component->GetClass()->GetName());

				FRegistryBuilder::FPathDesc ComponentFieldDesc;
				ComponentFieldDesc.Path = VersePathBuilder.ToView();
				ComponentFieldDesc.Parent = ClassScopePath;
				ComponentFieldDesc.Kind = EPathKind::Data;
				ComponentFieldDesc.ReadAccess = EVerseAccessLevel::Internal; // Default. Need to look up tags for the actual permissions if any
				ComponentFieldDesc.Flags = EFlags::None;
				OutPrefabRegistryBuilder.RegisterPath(ComponentFieldDesc);
			}
		}
	}
	return true;
}

bool FVersePathInjection::Ingest(const uLang::TSRef<uLang::CSemanticProgram>& SemanticProgram, const uLang::SProgramContext& ProgramContext, const uLang::SBuildContext& BuildContext)
{
	using namespace UE::VersePathRegistry;
	using namespace uLang;

	if (!GEnableVersePathRegistryPopulation)
	{
		return /*bHaltCompilation*/false;
	}

	// The compiler grants epic_internal access under the EpicInternalModulePrefixes
	FVersePathRegistry& Registry = FVersePathRegistry::Get();
	for (const uLang::CUTF8String& EpicInternalModulePrefix : SemanticProgram->_EpicInternalModulePrefixes)
	{
		FString DomainRoot = FULangConversionUtils::ULangStrToFString(EpicInternalModulePrefix);
		DomainRoot.RemoveFromEnd(TEXT("/"));
		Registry.DeclareEpicInternalCapableRoot(DomainRoot);
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathInjection::Ingest);
	for (const CAstCompilationUnit* CompilationUnit : SemanticProgram->_AstProject->OrderedCompilationUnits())
	{
		for (const CAstPackage* Package : CompilationUnit->Packages())
		{
			// InternalUser packages grant epic_internal access under their verse path,
			// regardless of package role
			if (!Package->_VersePath.IsEmpty()
				&& Verse::FPackageName::PackageRequiresInternalAPI(
					Package->_Name.AsCString(), static_cast<EVersePackageScope>(Package->_VerseScope))
				&& !(Package->_Role == uLang::ConstraintPackageRole))
			{
				Registry.DeclareEpicInternalCapableRoot(FULangConversionUtils::ULangStrToFString(Package->_VersePath));
			}

			// With fingerprints we only rebuild based on package granularity, so capture registry information per source package
			// so that we may update a package's path tree with what actually changed.
			const bool bIsSourcePackage = Package->_Role == uLang::EPackageRole::Source;
			if (!bIsSourcePackage && !GVersePathRegistryIngestExternalPackages)
			{
				continue;
			}

			::TSet<::TPair<FString, FString>> ClassToImportedClassPath;
			FRegistryBuilder RegistryBuilder(FULangConversionUtils::ULangStrToFString(Package->_Name));

			FVersePathVisitor Visitor(SemanticProgram, ClassToImportedClassPath, RegistryBuilder);
			Visitor.SetPackage(Package);

			Package->VisitChildren(Visitor);

			if (RegistryBuilder.Num())
			{
				if (ClassToImportedClassPath.Num())
				{
					PackageNameToClassPathPairs.Add(RegistryBuilder.GetPackageName(), MoveTemp(ClassToImportedClassPath));
				}
				OrderedPackageRegistries.Add(MoveTemp(RegistryBuilder));
			}
		}
	}

	return /*bHaltCompilation*/false;
}
