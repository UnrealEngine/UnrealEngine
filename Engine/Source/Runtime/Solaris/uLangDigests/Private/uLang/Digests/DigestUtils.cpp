// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/Digests/DigestUtils.h"

#include "Algo/TopologicalSort.h"
#include "HAL/IConsoleManager.h"

#include "uLang/Common/Common.h"
#include "Containers/SpscQueue.h"
#include "uLang/Common/Containers/Set.h"
#include "uLang/Common/Text/StringUtils.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Diagnostics/Glitch.h"
#include "uLang/SemanticAnalyzer/DigestGenerator.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/SourceProject/SourceDataProject.h"
#include "uLang/SourceProject/IFileSystem.h"
#include "uLang/SourceProject/SourceProjectWriter.h"
#include "uLang/SourceProject/SourceProjectUtils.h"
#include "uLang/SourceProject/VerseVersion.h"
#include "uLang/Syntax/VstNode.h"
#include "uLang/Syntax/VstPrint.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

namespace uLang
{
namespace DigestUtils
{

static bool GSortAmalgamatedDigestPackages = true;
static FAutoConsoleVariableRef CVarSortAmalgamatedDigestPackages(
    TEXT("Verse.SortAmalgamatedDigestPackages"),
    GSortAmalgamatedDigestPackages,
    TEXT("When true, packages are sorted topologically by dependency before their digests are amalgamated, so that definitions precede their uses in the amalgamated digest."),
    ECVF_Default);

int32_t RemoveEmptyModulesFromVst(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Vst)
{
    if (!Vst.IsValid())
    {
        return 0;
    }
    int32_t ModulesRemoved = 0;
    // NOTE: (yiliang.siew) Postorder DFS walk the VST and for any module without any children in its macro clause, remove it.
    constexpr int32_t DefaultArraySize = 64;
    TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> Stack;
    TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> Stack2;
    Stack.Reserve(DefaultArraySize);
    Stack2.Reserve(DefaultArraySize);
    Stack.Add(Vst);
    while (!Stack.IsEmpty())
    {
        const Verse::Vst::TNodeRef<Verse::Vst::Node> CurNode = Stack.Pop();
        // NOTE: (yiliang.siew) We skip over comments at this point because they can't have children that we'd be interested in pruning anyway.
        if (CurNode->IsA<Verse::Vst::Comment>())
        {
            continue;
        }
        Stack2.Add(CurNode);
        // Add the children in reverse order since the clauses are always on the right subtree.
        for (int32_t Index = CurNode->GetChildCount(); Index-- > 0;)
        {
            Stack.Add(CurNode->GetChildren()[Index]);
        }
    }
    while (!Stack2.IsEmpty())
    {
        const Verse::Vst::TNodeRef<Verse::Vst::Node> CurNode = Stack2.Pop();
        if (!CurNode->IsA<Verse::Vst::Macro>())
        {
            continue;
        }
        Verse::Vst::Macro& CurMacro = CurNode->As<Verse::Vst::Macro>();
        // NOTE: (yiliang.siew) We're working off the assumption that module macros will have the identifier as the
        // first child, followed by the module clause as the second child.
        if (CurMacro.GetChildCount() != 2)
        {
            continue;
        }

        // Only consider clauses that are part of a module macro invocation for removal of the entire module definition.
        bool bIsModule = false;
        const Verse::Vst::TNodeRef<Verse::Vst::Node>& ModuleMacroIdentifier = CurMacro.GetChildren()[0];
        if (ModuleMacroIdentifier
            && ModuleMacroIdentifier->IsA<Verse::Vst::Identifier>()
            && ModuleMacroIdentifier->As<Verse::Vst::Identifier>().GetSourceText() == "module")
        {
            bIsModule = true;
        }
        if (!bIsModule)
        {
            continue;
        }
        
        Verse::Vst::Clause* CurModuleClause = CurMacro.GetChildren()[1]->AsNullable<Verse::Vst::Clause>();
        if (!CurModuleClause)
        {
            continue;
        }

        // If a module only contains comments, it would already have been skipped by the check when doing the
        // traversal in the first stack.
        if (CurModuleClause->GetChildren().Num() > 0)
        {
            continue;
        }

        // At this point it means the `module` macro clause is empty.
        // We need to remove everything all the way up to the parent definition that defines this module which is empty.
        // Doing it manually in case the VST structure changes in the future and we don't want to unnecessarily delete
        // nodes that shouldn't be deleted.
        Verse::Vst::Node* MacroParentClauseToRemove = CurMacro.AccessParent();
        if (!MacroParentClauseToRemove || !MacroParentClauseToRemove->IsA<Verse::Vst::Clause>())
        {
            continue;
        }
        Verse::Vst::Node* DefinitionToRemove = MacroParentClauseToRemove->AccessParent();
        if (!DefinitionToRemove || !DefinitionToRemove->IsA<Verse::Vst::Definition>())
        {
            continue;
        }
        Verse::Vst::Node* DefinitionIdentifierToRemove = DefinitionToRemove->AccessChildren()[0];
        if (!DefinitionIdentifierToRemove || !DefinitionIdentifierToRemove->IsA<Verse::Vst::Identifier>())
        {
            continue;
        }

        CurModuleClause->RemoveFromParent();
        MacroParentClauseToRemove->RemoveFromParent();
        ModuleMacroIdentifier->RemoveFromParent();
        CurMacro.RemoveFromParent();
        DefinitionIdentifierToRemove->RemoveFromParent();
        DefinitionToRemove->RemoveFromParent();

        ++ModulesRemoved;
    }

    return ModulesRemoved;
}

const Verse::Vst::TNodeRef<Verse::Vst::Clause> FindOrAddModuleMacroToNodeByName(const Verse::Vst::TNodeRef<Verse::Vst::Node>& Node, const CUTF8StringView& ModuleName)
{
    // NOTE: (yiliang.siew) This only checks direct descendants of the snippet for the module; i.e. non-recursive.
    for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : Node->GetChildren())
    {
        ULANG_ASSERT(Child->NumRequiredChildren() <= 2);
        if (!Child->IsA<Verse::Vst::Definition>())
        {
            continue;
        }
        const Verse::Vst::NodeArray& DefinitionTerms = Child->GetChildren();
        const Verse::Vst::TNodeRef<Verse::Vst::Node>& LHS = DefinitionTerms[0];
        if (!LHS->IsA<Verse::Vst::Identifier>())
        {
            continue;
        }
        const Verse::Vst::TNodeRef<Verse::Vst::Node> VstClause = DefinitionTerms[1];
        if (!VstClause->IsA<Verse::Vst::Clause>() || VstClause->GetChildCount() == 0)
        {
            continue;
        }
        const Verse::Vst::TNodeRef<Verse::Vst::Node> VstMacro = VstClause->GetChildren()[0];
        if (!VstMacro->IsA<Verse::Vst::Macro>() || VstMacro->GetChildCount() < 2)
        {
            continue;
        }
        const Verse::Vst::NodeArray& MacroTerms = VstMacro->GetChildren();
        const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstModuleName = MacroTerms[0];
        if (!VstModuleName->IsA<Verse::Vst::Identifier>())
        {
            continue;
        }
        if (VstModuleName->As<Verse::Vst::Identifier>().GetSourceText() == "module" && LHS->As<Verse::Vst::Identifier>().GetSourceText() == ModuleName)
        {
            ULANG_ASSERT(MacroTerms[1]->IsA<Verse::Vst::Clause>());
            const Verse::Vst::TNodeRef<Verse::Vst::Clause>& Result = MacroTerms[1].As<Verse::Vst::Clause>();
            return Result;
        }
    }
    // NOTE: (yiliang.siew) If it doesn't exist we just insert it into the VST with the same expected structure.
    const Verse::Vst::TNodeRef<Verse::Vst::Identifier> NewMacroIdentifierVstNode = Verse::Vst::TNodeRef<Verse::Vst::Identifier>::New("module", Verse::NullWhence());
    const Verse::Vst::TNodeRef<Verse::Vst::Clause> NewMacroClauseVstNode = Verse::Vst::TNodeRef<Verse::Vst::Clause>::New(Verse::NullWhence(), Verse::Vst::Clause::EForm::HasSemicolonOrNewline);
    NewMacroClauseVstNode->SetNewLineAfter(true);    // so that the pretty printer doesn't use curly braces.
    const TArray<Verse::Vst::TNodeRef<Verse::Vst::Clause>> MacroChildren = {NewMacroClauseVstNode};
    const Verse::Vst::TNodeRef<Verse::Vst::Macro> NewMacroVstNode = Verse::Vst::TNodeRef<Verse::Vst::Macro>::New(Verse::NullWhence(), NewMacroIdentifierVstNode, MacroChildren);
    const Verse::Vst::TNodeRef<Verse::Vst::Clause> NewDefinitionClauseVstNode = Verse::Vst::TNodeRef<Verse::Vst::Clause>::New(Verse::NullWhence(), Verse::Vst::Clause::EForm::NoSemicolonOrNewline);
    NewDefinitionClauseVstNode->AppendChild(NewMacroVstNode);
    const Verse::Vst::TNodeRef<Verse::Vst::Identifier> NewModuleNameVstNode = Verse::Vst::TNodeRef<Verse::Vst::Identifier>::New(ModuleName, Verse::NullWhence());
    // NOTE: (yiliang.siew) We must make this "namespacing" module `<public>` as well.
    // TODO: (yiliang.siew) The `public` keyword is hardcoded in `SemanticProgram.cpp`. Should move this to some definition elsewhere.
    const Verse::Vst::TNodeRef<Verse::Vst::Identifier> PublicIdentifier = Verse::Vst::TNodeRef<Verse::Vst::Identifier>::New("public", Verse::NullWhence());
    const Verse::Vst::TNodeRef<Verse::Vst::Clause> PublicAttrClause = Verse::Vst::TNodeRef<Verse::Vst::Clause>::New(Verse::NullWhence(), Verse::Vst::Clause::EForm::IsAppendAttributeHolder);
    PublicAttrClause->AppendChild(PublicIdentifier);
    const Verse::Vst::TNodeRef<Verse::Vst::Clause> PublicAttrGroupClause = Verse::Vst::TNodeRef<Verse::Vst::Clause>::New(Verse::NullWhence(), Verse::Vst::Clause::EForm::Synthetic);
    PublicAttrGroupClause->AppendChild(PublicAttrClause);
    NewModuleNameVstNode->SetAux(PublicAttrGroupClause);
    const Verse::Vst::TNodeRef<Verse::Vst::Definition> NewDefinitionVstNode = Verse::Vst::TNodeRef<Verse::Vst::Definition>::New(Verse::NullWhence(), NewModuleNameVstNode, NewDefinitionClauseVstNode);
    NewDefinitionVstNode->SetNewLineAfter(true);
    Node->AppendChild(NewDefinitionVstNode);

    return NewMacroClauseVstNode;
}

ECompilerResult ParseTextToVstSnippet(const CUTF8String& Text, Verse::Vst::TNodeRef<Verse::Vst::Snippet>& OutVst, TSPtr<CDiagnostics>& OutDiagnostics)
{
    const SBuildManagerParams BuildManagerParams = {};
    TSRef<CProgramBuildManager> NewBuildManager = TSRef<CProgramBuildManager>::New(BuildManagerParams);
    const SBuildContext BuildContext = {};
    const ECompilerResult Result = NewBuildManager->ParseSnippet(OutVst, Text, BuildContext);
    OutDiagnostics = BuildContext._Diagnostics;

    return Result;
}

int32_t PruneDuplicateUsingMacrosFromVst(Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Vst)
{
    // NOTE: (yiliang.siew) At each scope, prune duplicate `using` macros. Do this by BFS and scheduling duplicates at each iteration for removal.
    if (!Vst.IsValid())
    {
        return 0;
    }
    TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> NodesToRemove;
    NodesToRemove.Reserve(64);
    TSpscQueue<Verse::Vst::TNodePtr<Verse::Vst::Node>> Queue;
    Queue.Enqueue(Vst);
    while (!Queue.IsEmpty())
    {
        Verse::Vst::TNodePtr<Verse::Vst::Node> CurNode = nullptr;
        ULANG_ENSURE(Queue.Dequeue(CurNode));
        ULANG_ENSURE(CurNode.IsValid());
        TMap<CUTF8String, Verse::Vst::TNodePtr<Verse::Vst::Node>> VisitedUsings;
        for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& CurChild : CurNode->GetChildren())
        {
            Queue.Enqueue(CurChild);
            if (!CurChild->IsA<Verse::Vst::Macro>() || CurChild->GetChildCount() != 2)
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> Identifier = CurChild->GetChildren()[0];
            if (!Identifier->IsA<Verse::Vst::Identifier>() || Identifier->As<Verse::Vst::Identifier>().GetSourceText() != "using")
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> Clause = CurChild->GetChildren()[1];
            if (!Clause->IsA<Verse::Vst::Clause>() || Clause->As<Verse::Vst::Clause>().GetChildCount() != 1)
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> PathLiteral = Clause->GetChildren()[0];
            if (!PathLiteral->IsA<Verse::Vst::PathLiteral>())
            {
                continue;
            }
            const CUTF8String& VRI = PathLiteral->As<Verse::Vst::PathLiteral>().GetSourceText();
            if (VisitedUsings.Contains(VRI))
            {
                NodesToRemove.Add(CurChild);
                continue;    // Don't bother traversing the subtree here since we're scheduling the parent for removal.
            }
            VisitedUsings.Insert(CUTF8String(VRI), CurChild);
        }
    }
    for (Verse::Vst::TNodeRef<Verse::Vst::Node> Node : NodesToRemove)
    {
        const bool bStat = Node->RemoveFromParent();
        ULANG_ENSURE(bStat == true);
    }

    return NodesToRemove.Num();
}

int32_t DeduplicateModulesFromVst(Verse::Vst::TNodeRef<Verse::Vst::Snippet>& Vst)
{
    // NOTE: (yiliang.siew) BFS search. At each scope, find the modules visited and add to the visited map for that scope.
    // Then for any subsequent modules found that already exist in the map, transfer its children to the existing module found.
    if (!Vst.IsValid())
    {
        return 0;
    }
    int32_t NumModulesMoved = 0;
    TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> ModulesToDeduplicate;
    ModulesToDeduplicate.Reserve(32);
    TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> ModulesToReparentTo;
    ModulesToReparentTo.Reserve(32);
    TSpscQueue<Verse::Vst::TNodePtr<Verse::Vst::Node>> Queue;
    Queue.Enqueue(Vst);
    while (!Queue.IsEmpty())
    {
        Verse::Vst::TNodePtr<Verse::Vst::Node> CurNode = nullptr;
        ULANG_ENSURE(Queue.Dequeue(CurNode));
        ULANG_ENSURE(CurNode.IsValid());
        TMap<CUTF8String, Verse::Vst::TNodePtr<Verse::Vst::Node>> VisitedModules;
        for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& ModuleDefinition : CurNode->GetChildren())
        {
            Queue.Enqueue(ModuleDefinition);
            if (!ModuleDefinition->IsA<Verse::Vst::Definition>() || ModuleDefinition->GetChildCount() != 2)
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleNameIdentifier = ModuleDefinition->GetChildren()[0];
            if (!ModuleNameIdentifier->IsA<Verse::Vst::Identifier>())
            {
                continue;
            }
            const CUTF8String ModuleName = ModuleNameIdentifier->As<Verse::Vst::Identifier>().GetSourceText();
            const Verse::Vst::TNodeRef<Verse::Vst::Node> MacroParentClause = ModuleDefinition->GetChildren()[1];
            ULANG_ENSURE(MacroParentClause != nullptr);
            if (!MacroParentClause->IsA<Verse::Vst::Clause>() || MacroParentClause->GetChildCount() != 1)
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> MacroNode = MacroParentClause->GetChildren()[0];
            if (!MacroNode->IsA<Verse::Vst::Macro>() || MacroNode->GetChildCount() != 2)
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleIdentifier = MacroNode->GetChildren()[0];
            if (!ModuleIdentifier->IsA<Verse::Vst::Identifier>() || ModuleIdentifier->As<Verse::Vst::Identifier>().GetSourceText() != "module")
            {
                continue;
            }
            const Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleClause = MacroNode->GetChildren()[1];
            if (!ModuleClause->IsA<Verse::Vst::Clause>())
            {
                continue;
            }
            if (const Verse::Vst::TNodePtr<Verse::Vst::Node>* ExistingModuleDefinition = VisitedModules.Find(ModuleName))
            {
                ModulesToDeduplicate.Add(ModuleDefinition->GetSharedSelf());
                ModulesToReparentTo.Add(ExistingModuleDefinition->AsRef());
            }
            else
            {
                VisitedModules.Insert(CUTF8String(ModuleName), ModuleDefinition->GetSharedSelf());
            }
        }
    }
    const int32_t NumModulesToDeduplicate = ModulesToDeduplicate.Num();
    ULANG_ENSURE(NumModulesToDeduplicate == ModulesToReparentTo.Num());
    // NOTE: (yiliang.siew) We de-duplicate in reverse order since this mapping was built via BFS and we don't want
    // to risk invalidation of the modules while re-parenting them around.
    for (int32_t Index = NumModulesToDeduplicate - 1; Index >= 0; --Index)
    {
        Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleToDeduplicate = ModulesToDeduplicate[Index];
        ULANG_ENSURE(ModuleToDeduplicate.IsValid());
        ULANG_ENSURE(ModuleToDeduplicate->IsA<Verse::Vst::Definition>());
        ULANG_ENSURE(ModuleToDeduplicate->GetChildCount() == 2);

        Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleToReparentTo = ModulesToReparentTo[Index];
        ULANG_ENSURE(ModuleToReparentTo.IsValid());
        ULANG_ENSURE(ModuleToReparentTo->IsA<Verse::Vst::Definition>());
        ULANG_ENSURE(ModuleToReparentTo->GetChildCount() == 2);

        // NOTE: (yiliang.siew) Walk to the children of the first module and transfer them to the other module to reparent to.
        Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleToDeduplicateClause = ModuleToDeduplicate->GetChildren()[1];
        ULANG_ENSURE(ModuleToDeduplicateClause->IsA<Verse::Vst::Clause>());
        ULANG_ENSURE(ModuleToDeduplicateClause->GetChildCount() == 1);
        Verse::Vst::TNodeRef<Verse::Vst::Node> MacroToDeduplicate = ModuleToDeduplicateClause->GetChildren()[0];
        ULANG_ENSURE(MacroToDeduplicate->IsA<Verse::Vst::Macro>());
        ULANG_ENSURE(MacroToDeduplicate->GetChildCount() == 2);
        Verse::Vst::TNodeRef<Verse::Vst::Node> MacroClauseToDeduplicate = MacroToDeduplicate->GetChildren()[1];
        ULANG_ENSURE(MacroClauseToDeduplicate->IsA<Verse::Vst::Clause>());

        Verse::Vst::TNodeRef<Verse::Vst::Node> ModuleToReparentClause = ModuleToReparentTo->GetChildren()[1];
        ULANG_ENSURE(ModuleToReparentClause->IsA<Verse::Vst::Clause>());
        ULANG_ENSURE(ModuleToReparentClause->GetChildCount() == 1);
        Verse::Vst::TNodeRef<Verse::Vst::Node> MacroToReparent = ModuleToReparentClause->GetChildren()[0];
        ULANG_ENSURE(MacroToReparent->IsA<Verse::Vst::Macro>());
        ULANG_ENSURE(MacroToReparent->GetChildCount() == 2);
        Verse::Vst::TNodeRef<Verse::Vst::Node> MacroClauseToReparent = MacroToReparent->GetChildren()[1];
        ULANG_ENSURE(MacroClauseToReparent->IsA<Verse::Vst::Clause>());

        // NOTE: (yiliang.siew) Because we want the transferred children to be printed on a newline,
        // we manually set that here.
        const int32_t NumMacroClauseToReparentChildren = MacroClauseToReparent->GetChildCount();
        if (NumMacroClauseToReparentChildren != 0)
        {
            MacroClauseToReparent->AccessChildren()[NumMacroClauseToReparentChildren - 1]->SetNewLineAfter(true);
        }

        Verse::Vst::Node::TransferChildren(MacroClauseToDeduplicate, MacroClauseToReparent);
        // NOTE: (yiliang.siew) If the clause we are transferring the children to only had one child previously, that would
        // have been given a `NoSemicolonOrNewline` form. If it will now have multiple children as a result of this deduplication,
        // we have to set the new form appropriately.
        if (Verse::Vst::Clause& CurrentClause = MacroClauseToReparent->As<Verse::Vst::Clause>();
            CurrentClause.GetForm() == Verse::Vst::Clause::EForm::NoSemicolonOrNewline
                && MacroClauseToReparent->GetChildCount() > 1)
        {
            CurrentClause.SetForm(Verse::Vst::Clause::EForm::HasSemicolonOrNewline);
        }
        // TODO: (yiliang.siew) If there are comments on the module definition, we'll lose them by doing this. Need to transfer them as well.
        ModuleToDeduplicate->RemoveFromParent();
    }

    return NumModulesMoved;
}

bool DoesPackageHaveSourceAvailable(const CSourcePackage& Package, IFileSystem& FileSystem)
{
    if (Package._RootModule->_Submodules.Num() + Package.GetNumSnippets() == 0)
    {
        return false;
    }

    const CUTF8String DirPath = Package.GetDirPath();
    if (DirPath.IsEmpty())
    {
        return false;
    }
    return Package.GetOrigin() == CSourcePackage::EOrigin::Memory || FileSystem.DoesDirectoryExist(DirPath.AsCString());
}

bool IsSnippetEmptyOrOnlyComments(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& InSnippet)
{
    if (InSnippet->IsEmpty())
    {
        return true;
    }
    // NOTE: (yiliang.siew) We only need to check block-level items, because if a block-level item isn't a comment
    // then by definition the snippet can't be empty.
    for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InSnippet->GetChildren())
    {
        if (!Child->IsA<Verse::Vst::Comment>())
        {
            return false;
        }
    }
    return true;
}

void PruneSnippetComments(const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& InSnippet)
{
    if (InSnippet->IsEmpty())
    {
        return;
    }
    for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InSnippet->GetChildren())
    {
        if (Verse::Vst::Comment* Comment = Child->AsNullable<Verse::Vst::Comment>(); Comment && Comment->GetTag<Verse::Vst::Comment::ECommentTag>() == Verse::Vst::Comment::ECommentTag::PerSnippetOnly)
        {
            Comment->RemoveFromParent();
        }
    }
}

namespace
{

// Prefer the dependencies the digest generator recorded as actually referenced by the digest over the declared source
// dependencies. Source-only dependencies would otherwise create spurious cycles, both between the amalgamated digest
// packages and when ordering packages within one.
const TArray<CUTF8String>& GetDigestDependencyPackages(const CSourcePackage& Package)
{
    return Package._Digest.IsSet() ? Package._Digest->_DependencyPackages : Package.GetSettings()._DependencyPackages;
}

void SortDigestPackagesTopologically(TArray<TSRef<CSourcePackage>>& InOutCandidatePackages, const CUTF8String& RootVRI)
{
    TMap<CUTF8StringView, TSRef<CSourcePackage>> PackagesByName;
    ::TArray<CUTF8StringView> Order; // Algo requires a UE range; uLang::TArray shadows the name in this namespace.
    Order.Reserve(InOutCandidatePackages.Num());
    for (const TSRef<CSourcePackage>& Package : InOutCandidatePackages)
    {
        PackagesByName.Insert(Package->GetName(), Package);
        Order.Add(Package->GetName());
    }

    // Dependencies that are not in Order (i.e. outside this root) are ignored by the sort.
    auto GetCandidateDependencies = [&PackagesByName](const CUTF8StringView& PackageName) -> const TArray<CUTF8String>&
    {
        static const TArray<CUTF8String> NoDependencies;
        if (const TSRef<CSourcePackage>* Package = PackagesByName.Find(PackageName))
        {
            return GetDigestDependencyPackages(**Package);
        }
        return NoDependencies;
    };

    // Sort strictly first so that cycles can be reported, since AllowCycles always succeeds. Order is unmodified on failure.
    if (!::Algo::TopologicalSort(Order, GetCandidateDependencies))
    {
        ULANG_LOGF(Warning, "A package dependency cycle was found while ordering digests for amalgamation under `%s`; packages in the cycle are amalgamated in arbitrary order.", RootVRI.AsCString());
        ::Algo::TopologicalSort(Order, GetCandidateDependencies, ::Algo::ETopologicalSort::AllowCycles);
    }

    InOutCandidatePackages.Reset();
    for (const CUTF8StringView& PackageName : Order)
    {
        InOutCandidatePackages.Add(*PackagesByName.Find(PackageName));
    }
}

} // namespace

static void AddDigestDependencyPackages(const CSourcePackage::SVersionedDigest& VersionedDigest, TSet<CUTF8String>& InOutDependencyPackages)
{
    // Add all dependencies, regardless if culled, we'll remap them later
    for (const CUTF8String& DependencyName : VersionedDigest._DependencyPackages)
    {
        ULANG_ENSURE(DependencyName.IsFilled());
        InOutDependencyPackages.Insert(CUTF8String(DependencyName));
    }
}

TOptional<CSourcePackage::SVersionedDigest> GetDigestToWrite(const CSourcePackage& Package, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String* Notes)
{
    if (!FilterVersePath.IsSet() || !Package._Digest.IsSet())
    {
        return Package._Digest;
    }
    if (!Program.IsValid() || !Program->GetIrProject().IsValid())
    {
        ULANG_LOGF(Warning, "No semantic program is available to generate a filtered digest for the package: %s!", Package.GetName().AsCString());
        return {};
    }
    const CAstPackage* AstPackage = Program->GetIrProject()->FindPackageByName(Package.GetName());
    if (!AstPackage)
    {
        ULANG_LOGF(Warning, "The package: %s was not found in the semantic program; its filtered digest could not be generated!", Package.GetName().AsCString());
        return {};
    }

    TSRef<CDiagnostics> Diagnostics = TSRef<CDiagnostics>::New();
    CUTF8String DigestCode;
    TArray<const CAstPackage*> DigestPackageDependencies;
    if (!DigestGenerator::Generate(*Program, *AstPackage, DigestGenerator::EDigestGenerationMode::Filtered, FilterVersePath, Diagnostics, Notes, DigestCode, DigestPackageDependencies))
    {
        ULANG_LOGF(Error, "Failed to generate a filtered digest for the package: %s!", Package.GetName().AsCString());
        for (const TSRef<SGlitch>& Glitch : Diagnostics->GetGlitches())
        {
            ULANG_LOGF(Error, "%s", Glitch->AsFormattedString().AsCString());
        }
        return {};
    }

    TArray<CUTF8String> DependencyPackageNames;
    DependencyPackageNames.Reserve(DigestPackageDependencies.Num());
    for (const CAstPackage* DependencyPackage : DigestPackageDependencies)
    {
        DependencyPackageNames.Add(DependencyPackage->_Name);
    }

    return CSourcePackage::SVersionedDigest{
        TSRef<CSourceDataSnippet>::New(Package._Digest->_Snippet->GetPath(), Move(DigestCode)),
        AstPackage->_EffectiveVerseVersion,
        Move(DependencyPackageNames)};
}

int32_t AmalgamateDigestsUnderRoot(const TSRef<CSourceProject>& Project, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String& RootVRI, const uint32_t EffectiveVerseVersion, const bool bAmalgamatePackagesWithSource,
    const TMap<CUTF8String, CUTF8String>& HiddenPackageNames, CUTF8String& OutAmalgamatedDigest, TArray<TSRef<CSourcePackage>>& OutPackagesAmalgamated, TArray<CUTF8String>& OutDependencyPackages, IFileSystem& FileSystem)
{
    TArray<TSRef<CSourcePackage>> PackagesAmalgamated;
    TSet<CUTF8String> DependencyPackagesVisited;
    Verse::Vst::TNodeRef<Verse::Vst::Snippet> AmalgamatedVst = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();

    // First, gather candidate packages that are viable for the amalgamated digest
    TArray<TSRef<CSourcePackage>> CandidatePackages;
    for (const CSourceProject::SPackage& Package : Project->_Packages)
    {
        const TSPtr<CSourcePackage> CurPackage = Package._Package;
        if (!ULANG_ENSUREF(CurPackage.IsValid(), "An invalid package was found!"))
        {
            continue;
        }
        // Is this package either hidden or already amalgamated?
        if (HiddenPackageNames.Contains(CurPackage->GetName()))
        {
            continue;
        }
        // Do not amalgamate packages with available source
        if (!bAmalgamatePackagesWithSource && DoesPackageHaveSourceAvailable(*CurPackage.Get(), FileSystem))
        {
            continue;
        }
        // Is this package under the requested root VRI?
        if (!CurPackage->GetSettings()._VersePath.ToStringView().StartsWith(RootVRI))
        {
            continue;
        }
        CandidatePackages.Add(CurPackage.AsRef());
    }

    if (GSortAmalgamatedDigestPackages)
    {
        // Since VNI package registration ordering is defined by static-initialization in monolithic (cooked) builds,
        // we must sort the packages topologically by dependency before amalgamating to ensure a valid ordering for cases
        // where we don't yet support out-of-order definitions due to implementation limitations such as parametric types
        SortDigestPackagesTopologically(CandidatePackages, RootVRI);
    }
    for (const TSRef<CSourcePackage>& CurPackage : CandidatePackages)
    {
        const CUTF8String& CurVRI = CurPackage->GetSettings()._VersePath;
        const TOptional<CSourcePackage::SVersionedDigest> VersionedDigest = GetDigestToWrite(*CurPackage, Program, FilterVersePath);
        if (!VersionedDigest.IsSet())
        {
            ULANG_LOGF(Warning, "The digest could not be determined for the package: %s!", CurPackage->GetName().AsCString());
            continue;
        }
        if (VersionedDigest->_EffectiveVerseVersion != EffectiveVerseVersion)
        {
            continue;
        }
        TSPtr<ISourceSnippet> DigestSnippet = VersionedDigest->_Snippet;
        if (DigestSnippet->GetPath().IsEmpty())
        {
            ULANG_LOGF(Warning, "The digest snippet path for the package: %s was empty!", CurPackage->GetName().AsCString());
            continue;
        }
        const TOptional<CUTF8String> MaybeDigestText = DigestSnippet->GetText();
        if (!MaybeDigestText.IsSet())
        {
            ULANG_LOGF(Warning, "No digest code could be determined for the snippet: %s!", DigestSnippet->GetPath().AsCString());
            continue;
        }
        const CUTF8String& DigestText = MaybeDigestText.GetValue();
        CUTF8StringBuilder DigestTextToAdd(DigestText);
        // NOTE: (yiliang.siew) We add extra newlines just for the sake of helping to separate different amalgamated digests.
        DigestTextToAdd.Append("\n\n");
        Verse::Vst::TNodeRef<Verse::Vst::Snippet> DigestVst = Verse::Vst::TNodeRef<Verse::Vst::Snippet>::New();
        TSPtr<CDiagnostics> ParseDiagnostics = nullptr;

        const CUTF8String DigestTextWithNewlines(DigestTextToAdd);
        const ECompilerResult ParseResult = ParseTextToVstSnippet(DigestTextWithNewlines, DigestVst, ParseDiagnostics);
        // NOTE: (yiliang.siew) If there is nothing in the digest except comments, do not bother amalgamating it.
        if (IsSnippetEmptyOrOnlyComments(DigestVst))
        {
            ULANG_LOGF(Verbose, "The digest for: %s is empty/has comments only; while still amalgamated, it will have no presence in the final digest.", DigestSnippet->GetPath().AsCString());
            PackagesAmalgamated.Add(CurPackage);
            AddDigestDependencyPackages(*VersionedDigest, DependencyPackagesVisited);
            continue;
        }
        if (IsCompileFailure(ParseResult))
        {
            ULANG_LOGF(Error, "The digest for: %s was not parseable; it was skipped during amalgamation!\nThe text attempted to be parsed was:\n%s\n", DigestSnippet->GetPath().AsCString(), DigestTextToAdd.AsCString());
            ULANG_ASSERT(ParseDiagnostics.IsValid());
            for (const TSRef<SGlitch>& Glitch : ParseDiagnostics->GetGlitches())
            {
                ULANG_LOGF(Error, Glitch->AsFormattedString().AsCString());
            }

            continue;
        }
        PruneSnippetComments(DigestVst);

        // NOTE: (yiliang.siew) Once we have determined the common VRI prefix, we must ensure that each digest we add has
        // the module hierarchy extended appropriately, so that its namespace in the amalgamated digest matches its original VRI namespace.
        // Because it is an error to define the same module macro twice, once each digest has been wrapped as needed
        // in module macros as needed, we have to make this is de-duplicated in the final amalgamated snippet that is formed.
        Verse::Vst::TNodeRef<Verse::Vst::Node> DestinationNode = AmalgamatedVst;
        if (CurVRI != RootVRI)
        {
            CUTF8StringView VRIDiff = CurVRI.ToStringView().SubViewTrimBegin(RootVRI.ByteLen());
            ULANG_ENSURE(VRIDiff.ByteLen() > 0);
            // NOTE: (yiliang.siew) Skip any slashes that are formed from the diff so that we support multiple types of VRIs passed in.
            if (*VRIDiff._Begin == '/')
            {
                VRIDiff = VRIDiff.SubViewTrimBegin(1);
            }
            TArray<CUTF8String> VRIElements;
            const UTF8Char* StartChar = VRIDiff._Begin;
            Verse::Vst::TNodeRef<Verse::Vst::Node> CurNode = AmalgamatedVst;
            for (const UTF8Char* Char = VRIDiff._Begin; Char != VRIDiff._End; ++Char)
            {
                if (*Char == '/')
                {
                    CurNode = FindOrAddModuleMacroToNodeByName(CurNode, {StartChar, Char});
                    StartChar = Char + 1;
                }
            }
            CurNode = FindOrAddModuleMacroToNodeByName(CurNode, {StartChar, VRIDiff._End});
            ULANG_ENSURE(CurNode.IsValid());
            DestinationNode = Move(CurNode);
        }

        // Make sure the last child in the destination node has a newline between it and the nodes we're going to append after it.
        if (DestinationNode->GetChildCount())
        {
            DestinationNode->AccessChildren().Last()->SetNewLineAfter(true);
        }

        // Append the digest's children to the destination node.
        Verse::Vst::Node::TransferChildren(DigestVst, DestinationNode);

        PackagesAmalgamated.Add(CurPackage);
        AddDigestDependencyPackages(*VersionedDigest, DependencyPackagesVisited);
    }
    // NOTE: (yiliang.siew) With the introduction of partial modules, two different modules with the same name can be in two
    // different packages. This means that after combining everything into one VST, we still need to walk it one more time to
    // check and de-duplicate them as needed.
    DeduplicateModulesFromVst(AmalgamatedVst);
    // NOTE: (yiliang.siew) We have to prune the `using` macros _after_ de-duplicating the modules, because after we have
    // de-duplicated them, the VST hierarchy has changed (the VST children get shifted around).
    PruneDuplicateUsingMacrosFromVst(AmalgamatedVst);
    
    // NOTE: (yiliang.siew) No point in exposing empty modules to end-users since there's nothing that they can do with them.
    RemoveEmptyModulesFromVst(AmalgamatedVst);
    OutAmalgamatedDigest = Verse::PrettyPrintVst(AmalgamatedVst);
    OutPackagesAmalgamated = PackagesAmalgamated;
    OutDependencyPackages.Reset();
    OutDependencyPackages.Reserve(static_cast<int32_t>(DependencyPackagesVisited.Num()));
    for (auto It = DependencyPackagesVisited.begin(); It != DependencyPackagesVisited.end(); ++It)
    {
        OutDependencyPackages.Add(*It);
    }

    return OutPackagesAmalgamated.Num();
}

SPackageRef CreateAmalgamatedDigestPackage(const CUTF8StringView& PackageName, const CUTF8StringView& PackageDirectoryPath, const CUTF8StringView& VRI, const CUTF8StringView& DigestBaseFileName, const TArray<CUTF8String>& PackageDependencies)
{
    SPackageRef Result = {};

    // NOTE: (yiliang.siew) This amalgamated package is a public API and is an external package. We specify a dummy VNI directory.
    Result._Desc = { ._Name = PackageName, ._DirPath = PackageDirectoryPath, ._FilePaths = {}, ._Settings = {VRI, EVerseScope::PublicAPI, EVerseDialect::Standard, EPackageRole::External, {}, {}, false, PackageDependencies, TOptional<CUTF8String>(DigestBaseFileName), false, false} };
    Result._ReadOnly = true;    // It's an amalgamated digest; don't let users edit it!
    Result._Build = false;      // This digest can't be built.

    return Result;
}

bool WriteAmalgamatedDigestWithVRI(const CUTF8StringView& DirectoryPath, const CUTF8StringView& VRI, const CUTF8StringView& DigestText, const CUTF8StringView& DigestBaseFileName, const TArray<CUTF8String>& DependencyPackages,
    CUTF8String& OutDigestFilePath, SPackageRef& OutNewDigestPackage, IFileSystem& FileSystem)
{
    if (VRI.IsEmpty() || DigestText.IsEmpty() || DirectoryPath.IsEmpty() || DigestBaseFileName.IsEmpty())
    {
        return false;
    }
    // NOTE: (yiliang.siew) We just format a user-readable directory name for the VRI that reflects the original VRI.
    CUTF8StringBuilder PackageDirectoryName(DigestBaseFileName);
    const CUTF8String PackageDirectoryPath = FilePathUtils::CombinePaths(DirectoryPath, PackageDirectoryName);
    const bool bDirectoryCreated = FileSystem.CreateDirectory(PackageDirectoryPath.AsCString());
    if (!bDirectoryCreated)
    {
        return false;
    }
    ULANG_ENSURE(FileSystem.DoesDirectoryExist(PackageDirectoryPath.AsCString()));
    // NOTE: (yiliang.siew) We clear out the directory of any old `.verse` files that already exist in order to avoid potential problems with
    // stale digests having been left behind. We're being more conservative here just in case we end up accidentally deleting the wrong thing.
    TArray<CUTF8String> FilesToDelete;
    FilesToDelete.Reserve(8);
    FileSystem.IterateDirectory(PackageDirectoryPath.AsCString(), true,
        // This needs to be a lambda because we're capturing the filesystem interface object to make use of it within the callback.
        [&FilesToDelete](const char* FileName, const char* DirectoryPath, bool bIsDirectory) -> bool
        {
            if (bIsDirectory)
            {
                return true;
            }
            if (FileName == nullptr)
            {
                return false;
            }
            CUTF8StringView Stem, Extension;
            FilePathUtils::SplitFileName(FileName, Stem, Extension);
            const CUTF8String FullPath = FilePathUtils::CombinePaths(DirectoryPath, FileName);
            if (Extension == SnippetExt)
            {
                ULANG_LOGF(Verbose, "Deleting stale digest: %s", FullPath.AsCString());
            }
            FilesToDelete.Add(FullPath);
            return true;
        });

    for (const CUTF8String& FilePath : FilesToDelete)
    {
        FileSystem.SetReadOnly(FilePath.AsCString(), false);
        FileSystem.DeleteFile(FilePath.AsCString());
    }

    CUTF8StringBuilder DigestFileName(PackageDirectoryName);
    DigestFileName.Append(".digest");
    DigestFileName.Append(SnippetExt);
    const CUTF8String DigestFilePath = FilePathUtils::CombinePaths(PackageDirectoryPath, DigestFileName.MoveToString());
    const bool bDigestWritten = FileSystem.FileWrite(DigestFilePath.AsCString(), reinterpret_cast<const char*>(DigestText.Data()), DigestText.ByteLen(), IFileSystem::EWriteFlags::EvenIfReadOnly);
    if (!bDigestWritten)
    {
        ULANG_LOGF(Error, "Failed to write digest text for: %s!", DigestFilePath.AsCString());
        return false;
    }

    FileSystem.SetReadOnly(DigestFilePath.AsCString(), true);
    OutDigestFilePath = DigestFilePath;
    OutNewDigestPackage = CreateAmalgamatedDigestPackage(PackageDirectoryName.MoveToString(), PackageDirectoryPath, VRI, DigestBaseFileName, DependencyPackages);
    return true;
}

int32_t CreateAmalgamatedDigestsPackages(const TSRef<CSourceProject>& Project, const TSPtr<CSemanticProgram>& Program, const TOptional<CUTF8String>& FilterVersePath, const CUTF8String& DirectoryToWrite, const CUTF8StringView& RootVRI, const CUTF8StringView& VRIDigestBaseName, const uint32_t EffectiveVerseVersion,
    const bool bAmalgamatePackagesWithSource, const CUTF8StringView& HeaderText, TMap<CUTF8String, CUTF8String>& OutHiddenPackageNames,
    CUTF8String& OutNewAmalgamatedDigestFilePath, CUTF8String& OutNewAmalgamatedDigestText, IFileSystem& FileSystem)
{
    CUTF8String AmalgamatedDigestText;
    TArray<TSRef<CSourcePackage>> PackagesAmalgamated;
    TArray<CUTF8String> DependencyPackages;
    const int32_t NumDigestsAmalgamated = DigestUtils::AmalgamateDigestsUnderRoot(
        Project, Program, FilterVersePath, RootVRI, EffectiveVerseVersion, bAmalgamatePackagesWithSource, OutHiddenPackageNames, AmalgamatedDigestText, PackagesAmalgamated, DependencyPackages, FileSystem);
    if (NumDigestsAmalgamated > 0 && !AmalgamatedDigestText.IsEmpty())
    {
        CUTF8StringBuilder VersionedPackageNameBuilder(VRIDigestBaseName);
        if (EffectiveVerseVersion != Verse::Version::Default)
        {
            VersionedPackageNameBuilder.AppendFormat("_v%u", EffectiveVerseVersion);
        }
        CUTF8String VersionedPackageName = VersionedPackageNameBuilder.MoveToString();

        ULANG_LOGF(Display, "%d snippets were amalgamated under root VRI %s for package %s", NumDigestsAmalgamated, CUTF8String(RootVRI).AsCString(), VersionedPackageName.AsCString());
        CUTF8String AmalgamatedDigestFilePath;
        SPackageRef NewAmalgamatedDigestPackage = {};

        // NOTE: (yiliang.siew) Prefix the digest text with boilerplate.
        CUTF8StringBuilder AmalgamatedDigestTextBuilder(HeaderText);
        AmalgamatedDigestTextBuilder.Append(AmalgamatedDigestText);

        OutNewAmalgamatedDigestText = AmalgamatedDigestTextBuilder.MoveToString();
        const bool bDigestWritten = WriteAmalgamatedDigestWithVRI(DirectoryToWrite, RootVRI, OutNewAmalgamatedDigestText, VersionedPackageName.ToStringView(), DependencyPackages, AmalgamatedDigestFilePath, NewAmalgamatedDigestPackage, FileSystem);
        if (!bDigestWritten)
        {
            ULANG_LOGF(Error, "Failed to write amalgamated digest: %s to disk!", AmalgamatedDigestFilePath.AsCString());
            return 0;
        }

        ULANG_LOGF(Display, "Successfully wrote amalgamated digest: %s", AmalgamatedDigestFilePath.AsCString());
        OutNewAmalgamatedDigestFilePath = AmalgamatedDigestFilePath;

        // Now that we have amalgamated these packages, mark them hidden and point them to the amalgamated digest package instead
        for (const TSRef<CSourcePackage>& Package : PackagesAmalgamated)
        {
            OutHiddenPackageNames.Insert(CUTF8String(Package->GetName()), VersionedPackageName);
        }
    }
    return NumDigestsAmalgamated;
}

}    // namespace DigestUtils
}    // namespace uLang
