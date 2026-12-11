// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SVerseExplorer.h"
#include "VerseExplorerItem.h"

#include "Algo/AnyOf.h"
#include "Algo/StableSort.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Async/Async.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlRevision.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/PathViews.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "Misc/FileHelper.h"
#include "Misc/MessageDialog.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "SolEditorSettings.h"
#include "ISolarisEditorModule.h"
#include "SourceControlOperations.h"
#include "Dialog/SCustomDialog.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "SolarisLoadCompilerModule.h"
#include "SourceControlHelpers.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "ULangUEUtils.h"
#include "VerseFileDefinitions.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Views/STreeView.h"
#include "uLang/SourceProject/SourceFileProject.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseExplorer, Log, All);

#define LOCTEXT_NAMESPACE "VerseExplorer"

namespace
{
	/** Drag payload for copying or moving a single Verse Explorer item to another folder */
	class FVerseExplorerDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FVerseExplorerDragDropOp, FDecoratedDragDropOp)

		TSharedPtr<FVerseExplorerItem> DraggedItem;

		static TSharedRef<FVerseExplorerDragDropOp> New(const TSharedPtr<FVerseExplorerItem>& InItem)
		{
			TSharedRef<FVerseExplorerDragDropOp> Operation = MakeShared<FVerseExplorerDragDropOp>();
			Operation->DraggedItem = InItem;
			Operation->CurrentHoverText = FText::Format(
				LOCTEXT("DragCopyOrMoveDefault", "Copy or move '{0}'"),
				FText::FromString(InItem.IsValid() ? InItem->DisplayName : FString()));
			Operation->SetupDefaults();
			Operation->Construct();
			return Operation;
		}

		void SetFeedback(bool bCanDrop, const FText& Message)
		{
			SetToolTip(Message, FAppStyle::GetBrush(bCanDrop
				? TEXT("Graph.ConnectorFeedback.OK")
				: TEXT("Graph.ConnectorFeedback.Error")));
		}
	};
}

/** Leaving forwarding definitions behind when Verse files move, so Verse code and content that use the old location keep working. */
namespace VerseExplorerForwarding
{
	static bool bOfferForwardingDefinitions = false;
	static FAutoConsoleVariableRef CVarOfferForwardingDefinitions(
		TEXT("sol.VerseExplorer.OfferForwardingDefinitions"),
		bOfferForwardingDefinitions,
		TEXT("When Verse files are moved or renamed in the Verse Explorer, offer to leave forwarding definitions behind at their old location."));

	/** Plugins of UEFN projects are named by GUID, so users know them by their friendly name and Verse path. */
	static FText GetPluginDisplayText(const IPlugin& Plugin)
	{
		const FString& FriendlyName = Plugin.GetFriendlyName();
		const FString& Name = FriendlyName.IsEmpty() ? Plugin.GetName() : FriendlyName;
		const FString& VersePath = Plugin.GetVersePath();
		return VersePath.IsEmpty()
			? FText::FromString(Name)
			: FText::Format(LOCTEXT("PluginDisplayText", "{0} ({1})"), FText::FromString(Name), FText::FromString(VersePath));
	}

	/**
	 * Whether Directory or one of its parents up to Plugin's content directory holds a .vmodule file. The compiler still
	 * supports legacy .vmodule files, which rename the module of their folder and merge the folders below it into that
	 * module, so modules there can't be derived from folders.
	 */
	static bool HasModuleFileOnPath(const IPlugin& Plugin, const FString& Directory)
	{
		FString ContentDir = FPaths::ConvertRelativePathToFull(Plugin.GetContentDir());
		FPaths::NormalizeDirectoryName(ContentDir);
		FString CurrentDir = FPaths::ConvertRelativePathToFull(Directory);
		FPaths::NormalizeDirectoryName(CurrentDir);

		for (;;)
		{
			TArray<FString> ModuleFiles;
			IFileManager::Get().FindFiles(ModuleFiles, *(CurrentDir / TEXT("*.vmodule")), /*Files*/ true, /*Directories*/ false);
			if (!ModuleFiles.IsEmpty())
			{
				return true;
			}
			if (CurrentDir.Len() <= ContentDir.Len())
			{
				return false;
			}
			CurrentDir = FPaths::GetPath(CurrentDir);
		}
	}

	/**
	 * Whether Verse code in Plugin can refer to Dependency. Mirrors the dependencies FSolarisModule compiles a plugin with:
	 * the plugins its descriptor references, whether enabled or not, plus the ones the host adds, such as the public
	 * plugins of referenced projects. Dependencies of dependencies don't count.
	 */
	static bool CanVerseReference(const TSharedRef<IPlugin>& Plugin, const TSharedRef<IPlugin>& Dependency)
	{
		IPluginManager& PluginManager = IPluginManager::Get();
		for (const FPluginReferenceDescriptor& Reference : Plugin->GetDescriptor().Plugins)
		{
			if (PluginManager.FindPluginFromDescriptor(Reference) == Dependency)
			{
				return true;
			}
		}

		const FOnRequestPluginOverriddenDependencies& RequestOverriddenDependencies = ISolarisModule::Get().OnRequestPluginOverriddenDependencies();
		if (RequestOverriddenDependencies.IsBound())
		{
			const TOptional<TArray<TSharedRef<IPlugin>>> OverriddenDependencies = RequestOverriddenDependencies.Execute(Plugin);
			return OverriddenDependencies.IsSet() && OverriddenDependencies->Contains(Dependency);
		}
		return false;
	}

	enum class EMoveChoice : uint8
	{
		Cancel,
		Move,
		MoveAndForward,
		/** Compile all Verse packages from source, for the build information some files lack, and ask again. */
		CompileNonIncremental,
	};

	/** An issue that prevents forwarding for every file of a move, which the move dialog lists. */
	struct FMoveIssue
	{
		FText Text;
		/** Whether a build of all Verse packages from source resolves the issue, which the dialog then offers. */
		bool bNeedsFullBuild = false;
	};

	/** Ordered by how much a message matters for leaving forwarding definitions behind. */
	enum class EMoveMessageSeverity : uint8
	{
		/**
		 * An issue prevents leaving forwarding definitions behind for a whole file, for all files in a folder, or for every
		 * file if it's about the whole move. Only this issue is shown, on the file or folder it's about; the files of a
		 * blocked folder show none of their own.
		 */
		BlockingFile,
		/** A definition won't be forwarded. */
		Warning,
		/** Other information. */
		Info,
		/** A definition gets a forwarding definition. */
		Forwardable,
	};

	class IMoveTreeNode;
	class FMoveTreeMessage;
	class FMoveTreeFileNode;
	class FMoveTreeFile;
	class FMoveTreeDir;
	using FMoveTreeNodeRef = TSharedRef<IMoveTreeNode>;

	/**
	 * A node of the move dialog's tree: a message about leaving forwarding definitions behind for a moved folder or file, or
	 * the folder or file itself, see FMoveTreeMessage and FMoveTreeFileNode. The nodes form the tree, see FMoveTree. Its root
	 * is the moved item, and below it are all the folders and files it moves, the empty ones too, so the tree also lists what
	 * the move relocates.
	 */
	class IMoveTreeNode
	{
	public:
		virtual ~IMoveTreeNode() = default;

		/** The severity of a message, or the most severe message about a folder or file or anything in it, Forwardable if there is none. */
		virtual EMoveMessageSeverity GetSeverity() const = 0;

		/** What the move dialog shows for the entry: a message's text, or the name of a folder or file. */
		virtual FText GetLabel() const = 0;

		/** The entries below the entry, see FMoveTreeFileNode::Children. A message has none. */
		virtual TConstArrayView<FMoveTreeNodeRef> GetChildren() const
		{
			return {};
		}

		/**
		 * The children the move dialog shows. A folder blocked by an issue of its own only shows its messages: nothing refers
		 * to the folders and files in it anymore. Only valid once PrepareForwarding finished, which sorts the children, see
		 * FMoveTreeFileNode::SortChildren.
		 */
		virtual TConstArrayView<FMoveTreeNodeRef> GetDisplayChildren() const
		{
			return GetChildren();
		}

		virtual const FMoveTreeMessage* AsMessage() const { return nullptr; }
		virtual const FMoveTreeFileNode* AsFileNode() const { return nullptr; }
		virtual const FMoveTreeFile* AsFile() const { return nullptr; }
		virtual const FMoveTreeDir* AsDir() const { return nullptr; }

		FMoveTreeFileNode* AsFileNode() { return const_cast<FMoveTreeFileNode*>(AsConst(*this).AsFileNode()); }
		FMoveTreeFile* AsFile() { return const_cast<FMoveTreeFile*>(AsConst(*this).AsFile()); }
		FMoveTreeDir* AsDir() { return const_cast<FMoveTreeDir*>(AsConst(*this).AsDir()); }
	};

	/** A message about the folder or file whose entry holds it. */
	class FMoveTreeMessage : public IMoveTreeNode
	{
	public:
		FMoveTreeMessage(const EMoveMessageSeverity InSeverity, FText InText)
			: Severity(InSeverity)
			, Text(MoveTemp(InText))
		{
		}

		virtual EMoveMessageSeverity GetSeverity() const override
		{
			return Severity;
		}

		virtual FText GetLabel() const override
		{
			return Text;
		}

		virtual const FMoveTreeMessage* AsMessage() const override
		{
			return this;
		}

	private:
		EMoveMessageSeverity Severity;
		FText Text;
	};

	/** What a moved folder and a moved file share: their name, the messages about them and the severity those give them. */
	class FMoveTreeFileNode : public IMoveTreeNode
	{
	public:
		FMoveTreeFileNode(FString InName)
			: Name(MoveTemp(InName))
		{
		}

		virtual EMoveMessageSeverity GetSeverity() const override
		{
			// The severity enum is ordered from most to least severe.
			EMoveMessageSeverity Severity = EMoveMessageSeverity::Forwardable;
			for (const FMoveTreeNodeRef& Child : Children)
			{
				Severity = FMath::Min(Severity, Child->GetSeverity());
				if (Severity == EMoveMessageSeverity::BlockingFile)
				{
					break;
				}
			}
			return Severity;
		}
		virtual FText GetLabel() const override
		{
			return FText::FromString(Name);
		}
		virtual TConstArrayView<FMoveTreeNodeRef> GetChildren() const override
		{
			return Children;
		}
		virtual TConstArrayView<FMoveTreeNodeRef> GetDisplayChildren() const override
		{
			if (HasBlockingMessage()) // Don't show other entries if there are blocking issues.
			{
				// Once SortChildren ran, the messages come first.
				int32 NumMessages = 0;
				while (NumMessages < Children.Num() && Children[NumMessages]->AsMessage())
				{
					++NumMessages;
				}
				return MakeArrayView(Children.GetData(), NumMessages);
			}
			return Children;
		}
		using IMoveTreeNode::AsFileNode;
		virtual const FMoveTreeFileNode* AsFileNode() const override
		{
			return this;
		}

		const FString& GetName() const
		{
			return Name;
		}

		/**
		 * Whether a message about the folder or file itself blocks it: no file in it gets a forwarding file, and only that
		 * issue is shown. The folders and files in a blocked folder are blocked too, which FMoveTree's walks tell.
		 */
		bool HasBlockingMessage() const
		{
			return Algo::AnyOf(Children, [](const FMoveTreeNodeRef& Child)
			{
				return Child->AsMessage() && Child->GetSeverity() == EMoveMessageSeverity::BlockingFile;
			});
		}

		/** Adds a message about the folder or file. */
		void AddMessage(const EMoveMessageSeverity Severity, FText Text)
		{
			Children.Add(MakeShared<FMoveTreeMessage>(Severity, MoveTemp(Text)));
		}

		/** Adds a folder or file in the folder. */
		void AddChild(const FMoveTreeNodeRef& Child)
		{
			Children.Add(Child);
		}

		/**
		 * Orders the children, and theirs, as the move dialog shows them, which GetDisplayChildren relies on: by kind,
		 * messages before folders before files, then by severity, most severe first, then folders and files by name. The sort
		 * is stable, so messages of the same severity keep the order of the definitions in the file.
		 */
		void SortChildren()
		{
			for (const FMoveTreeNodeRef& Child : Children)
			{
				if (FMoveTreeFileNode* ChildNode = Child->AsFileNode())
				{
					ChildNode->SortChildren();
				}
			}
			Algo::StableSort(Children, [](const FMoveTreeNodeRef& Left, const FMoveTreeNodeRef& Right)
			{
				if (bool bLeftIsMessage = Left->AsMessage() != nullptr; bLeftIsMessage != (Right->AsMessage() != nullptr))
				{
					return bLeftIsMessage;
				}
				if (bool bLeftIsDir = Left->AsDir() != nullptr; bLeftIsDir != (Right->AsDir() != nullptr))
				{
					return bLeftIsDir;
				}
				if (const EMoveMessageSeverity LeftSeverity = Left->GetSeverity(), RightSeverity = Right->GetSeverity(); LeftSeverity != RightSeverity)
				{
					return LeftSeverity < RightSeverity;
				}
				const FMoveTreeFileNode* LeftNode = Left->AsFileNode();
				return LeftNode && LeftNode->GetName().Compare(Right->AsFileNode()->GetName(), ESearchCase::IgnoreCase) < 0;
			});
		}

	private:
		FString Name;
		/** The messages about the folder or file and, for a folder, the folders and files in it, in the order SortChildren gives them. */
		TArray<FMoveTreeNodeRef> Children;
	};

	/** A moved file. Its children are its messages. */
	class FMoveTreeFile : public FMoveTreeFileNode
	{
	public:
		using FMoveTreeFileNode::FMoveTreeFileNode;

		using IMoveTreeNode::AsFile;
		virtual const FMoveTreeFile* AsFile() const override
		{
			return this;
		}

		/** Whether the file has the extension Extension, case insensitive. */
		bool HasExtension(const TCHAR* Extension) const
		{
			return FPaths::GetExtension(GetName()).Equals(Extension, ESearchCase::IgnoreCase);
		}

		bool IsVerseFile() const
		{
			return HasExtension(TEXT("verse"));
		}

		/** Whether the old file is replaced by a forwarding file. Otherwise it is deleted. */
		bool HasForwardableDefinitions() const
		{
			return Algo::AnyOf(Contents.Definitions, [](const FVerseFileDefinition& Definition) { return Definition.bForwardable; });
		}

		const FVerseFileContents& GetContents() const { return Contents; }
		FVerseFileContents& GetContents() { return Contents; }

	private:
		FVerseFileContents Contents;
	};

	/** A moved folder. Its children are its messages, then the folders and then the files in it. */
	class FMoveTreeDir : public FMoveTreeFileNode
	{
	public:
		using FMoveTreeFileNode::FMoveTreeFileNode;

		using IMoveTreeNode::AsDir;
		virtual const FMoveTreeDir* AsDir() const override
		{
			return this;
		}
	};

	/**
	 * The folders and files a move relocates: the entry of the moved folder or file, with the entries of everything in it
	 * below it, and the disk paths of the folders it moves from and to. The entries only hold their names, so their paths
	 * are rebuilt from the tree's as it's walked.
	 */
	struct FMoveTree
	{
		FMoveTree(FString InOldFolderPath, FString InNewFolderPath, FString InNewName, const TSharedRef<FMoveTreeFileNode>& InRoot)
			: OldFolderPath(MoveTemp(InOldFolderPath))
			, NewFolderPath(MoveTemp(InNewFolderPath))
			, NewName(MoveTemp(InNewName))
			, Root(InRoot)
		{
		}

		/** Whether Predicate(const FMoveTreeFile&) holds for Entry, if it's a file, or for a file in it, or below it. */
		template <typename PredicateType>
		static bool AnyFile(const IMoveTreeNode& Entry, const PredicateType& Predicate)
		{
			if (const FMoveTreeFile* File = Entry.AsFile())
			{
				return Predicate(*File);
			}
			return Algo::AnyOf(Entry.GetChildren(), [&Predicate](const FMoveTreeNodeRef& Child) { return AnyFile(*Child, Predicate); });
		}

		/** Whether Predicate(const FMoveTreeFile&) holds for a moved file. */
		template <typename PredicateType>
		bool AnyFile(const PredicateType& Predicate) const
		{
			return AnyFile(*Root, Predicate);
		}

		/** Whether Entry is a Verse file, or a folder that holds one, or a folder that does. */
		static bool HoldsVerseFiles(const IMoveTreeNode& Entry)
		{
			return AnyFile(Entry, [](const FMoveTreeFile& File) { return File.IsVerseFile(); });
		}

		/** Whether the move relocates a Verse file. Only those have definitions to forward. */
		bool HoldsVerseFiles() const
		{
			return HoldsVerseFiles(*Root);
		}

		/**
		 * Calls Visit(IMoveTreeNode&, FStringView OldPath, FStringView NewPath, bool bBlocked) with the moved folder or file
		 * and every folder and file below it, each folder before what's in it, with its disk paths before and after the move,
		 * and whether it's blocked: by an issue of its own or of a folder holding it, see FMoveTreeFileNode::HasBlockingMessage. A
		 * blocking issue Visit adds to a folder blocks the folders and files in it on the same walk. The paths are views of
		 * the walk's buffers, valid during the call. The order is the same on every walk.
		 */
		template <typename VisitorType>
		void ForEachFolderAndFile(const VisitorType& Visit)
		{
			Walk(Visit);
		}

		/** Like ForEachFolderAndFile, with Visit(const IMoveTreeNode&, FStringView OldPath, FStringView NewPath, bool bBlocked). */
		template <typename VisitorType>
		void ForEachFolderAndFile(const VisitorType& Visit) const
		{
			Walk([&Visit](IMoveTreeNode& Entry, const FStringView EntryOldPath, const FStringView EntryNewPath, const bool bBlocked)
			{
				Visit(AsConst(Entry), EntryOldPath, EntryNewPath, bBlocked);
			});
		}

		/** Like ForEachFolderAndFile, for the Verse files only, with Visit(FMoveTreeFile&, FStringView OldPath, FStringView NewPath, bool bBlocked). */
		template <typename VisitorType>
		void ForEachVerseFile(const VisitorType& Visit)
		{
			Walk([&Visit](IMoveTreeNode& Entry, const FStringView EntryOldPath, const FStringView EntryNewPath, const bool bBlocked)
			{
				if (FMoveTreeFile* File = Entry.AsFile(); File && File->IsVerseFile())
				{
					Visit(*File, EntryOldPath, EntryNewPath, bBlocked);
				}
			});
		}

		/** The disk paths of the folder that holds the moved folder or file before the move, and of the one it moves to. */
		FString OldFolderPath;
		FString NewFolderPath;
		/** The name the moved folder or file has after the move: Root's unless it's renamed. */
		FString NewName;
		TSharedRef<FMoveTreeFileNode> Root;

	private:
		/** The walk doesn't change the entries itself, so a const tree can walk them for a visitor that takes them const. */
		template <typename VisitorType>
		void Walk(const VisitorType& Visit) const
		{
			TStringBuilder<256> EntryOldPath;
			TStringBuilder<256> EntryNewPath;
			FPathViews::Append(EntryOldPath, OldFolderPath, Root->GetName());
			FPathViews::Append(EntryNewPath, NewFolderPath, NewName);
			VisitFolderAndFiles(*Root, EntryOldPath, EntryNewPath, /*bParentBlocked*/ false, Visit);
		}

		/** Entry is a folder or file, at EntryOldPath and EntryNewPath, which hold the paths of what's in it in turn. */
		template <typename VisitorType>
		static void VisitFolderAndFiles(IMoveTreeNode& Entry, FStringBuilderBase& EntryOldPath, FStringBuilderBase& EntryNewPath, bool bParentBlocked, const VisitorType& Visit)
		{
			const FMoveTreeFileNode* Node = Entry.AsFileNode();
			const bool bBlocked = bParentBlocked || Node->HasBlockingMessage();
			Visit(Entry, EntryOldPath.ToView(), EntryNewPath.ToView(), bBlocked);
			if (!Entry.AsDir())
			{
				return;
			}

			// Visit may have added the issue that blocks the folder.
			const bool bBlocksContents = bBlocked || Node->HasBlockingMessage();
			const int32 OldPathLen = EntryOldPath.Len();
			const int32 NewPathLen = EntryNewPath.Len();
			for (const FMoveTreeNodeRef& Child : Node->GetChildren())
			{
				if (const FMoveTreeFileNode* ChildNode = Child->AsFileNode())
				{
					FPathViews::Append(EntryOldPath, ChildNode->GetName());
					FPathViews::Append(EntryNewPath, ChildNode->GetName());
					VisitFolderAndFiles(*Child, EntryOldPath, EntryNewPath, bBlocksContents, Visit);
					EntryOldPath.RemoveSuffix(EntryOldPath.Len() - OldPathLen);
					EntryNewPath.RemoveSuffix(EntryNewPath.Len() - NewPathLen);
				}
			}
		}
	};

	/** How the move dialog shows a severity. */
	struct FSeverityIcon
	{
		const FSlateBrush* Brush = nullptr;
		FSlateColor Color = FLinearColor::White;
		FText ToolTip;
	};

	static FSeverityIcon GetSeverityIcon(const EMoveMessageSeverity Severity)
	{
		FSeverityIcon Icon;
		switch (Severity)
		{
		case EMoveMessageSeverity::BlockingFile:
			Icon.Brush = FAppStyle::Get().GetBrush("Icons.ErrorWithColor");
			Icon.ToolTip = LOCTEXT("SeverityBlockingTooltip", "Blocking issue");
			break;
		case EMoveMessageSeverity::Warning:
			Icon.Brush = FAppStyle::Get().GetBrush("Icons.WarningWithColor");
			Icon.ToolTip = LOCTEXT("SeverityWarningTooltip", "Warning");
			break;
		case EMoveMessageSeverity::Forwardable:
			Icon.Brush = FAppStyle::Get().GetBrush("Icons.SuccessWithColor");
			Icon.ToolTip = LOCTEXT("SeverityForwardableTooltip", "Forwardable");
			break;
		case EMoveMessageSeverity::Info:
		default:
			// Icons.InfoWithColor is tinted with the foreground color, not blue.
			Icon.Brush = FAppStyle::Get().GetBrush("Icons.Info");
			Icon.Color = FStyleColors::AccentBlue;
			Icon.ToolTip = LOCTEXT("SeverityInfoTooltip", "Information");
			break;
		}
		return Icon;
	}

	/** The move dialog's messages, in a tree of the moved folders and files. */
	class SMoveMessageTree : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SMoveMessageTree) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const FMoveTreeNodeRef& Root)
		{
			// The moved folder or file is the root.
			RootEntries = { Root };

			MessageStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
			MessageStyle.Font.Size -= 1.0f;

			ChildSlot
			[
				SAssignNew(TreeView, STreeView<FMoveTreeNodeRef>)
				.TreeItemsSource(&RootEntries)
				.SelectionMode(ESelectionMode::None)
				.OnGetChildren_Lambda([](FMoveTreeNodeRef Entry, TArray<FMoveTreeNodeRef>& OutChildren)
				{
					OutChildren.Append(Entry->GetDisplayChildren());
				})
				.OnGenerateRow_Lambda([this](FMoveTreeNodeRef Entry, const TSharedRef<STableViewBase>& OwnerTable) -> TSharedRef<ITableRow>
				{
					const FSeverityIcon Icon = GetSeverityIcon(Entry->GetSeverity());

					// Messages are read-only editable text, so they can be selected and copied.
					TSharedRef<SWidget> Label = Entry->AsMessage()
						? StaticCastSharedRef<SWidget>(SNew(SMultiLineEditableText)
							.IsReadOnly(true)
							.AutoWrapText(true)
							.TextStyle(&MessageStyle)
							.Text(Entry->GetLabel()))
						: StaticCastSharedRef<SWidget>(SNew(STextBlock)
							.ColorAndOpacity(FSlateColor::UseSubduedForeground())
							.Text(Entry->GetLabel()));

					return SNew(STableRow<FMoveTreeNodeRef>, OwnerTable)
						.Padding(FMargin(0.0f, 2.0f))
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Top)
							.Padding(0.0f, 0.0f, 6.0f, 0.0f)
							[
								SNew(SImage)
								.Image(Icon.Brush)
								.ColorAndOpacity(Icon.Color)
								.ToolTipText(Icon.ToolTip)
							]
							+ SHorizontalBox::Slot()
							.FillWidth(1.0f)
							[
								Label
							]
						];
				})
			];

			for (const FMoveTreeNodeRef& Entry : RootEntries)
			{
				ExpandIssues(Entry);
			}
		}

		/** Expands or collapses every folder and file. */
		void SetAllExpanded(const bool bExpanded)
		{
			for (const FMoveTreeNodeRef& Entry : RootEntries)
			{
				SetExpandedRecursive(Entry, bExpanded);
			}
		}

	private:
		static bool HoldsFilesOrMessages(const IMoveTreeNode& Entry)
		{
			return !Entry.AsDir() || Algo::AnyOf(Entry.GetChildren(), [](const FMoveTreeNodeRef& Child) { return HoldsFilesOrMessages(*Child); });
		}

		/** Expands what has something to report: everything but folders with neither files nor messages and what will be forwarded as is. */
		void ExpandIssues(const FMoveTreeNodeRef& Entry)
		{
			if (Entry->GetChildren().IsEmpty() || Entry->GetSeverity() == EMoveMessageSeverity::Forwardable || !HoldsFilesOrMessages(*Entry))
			{
				return;
			}
			TreeView->SetItemExpansion(Entry, true);
			for (const FMoveTreeNodeRef& Child : Entry->GetDisplayChildren())
			{
				ExpandIssues(Child);
			}
		}

		void SetExpandedRecursive(const FMoveTreeNodeRef& Entry, const bool bExpanded)
		{
			if (Entry->GetChildren().IsEmpty())
			{
				return;
			}
			TreeView->SetItemExpansion(Entry, bExpanded);
			for (const FMoveTreeNodeRef& Child : Entry->GetDisplayChildren())
			{
				SetExpandedRecursive(Child, bExpanded);
			}
		}

		TArray<FMoveTreeNodeRef> RootEntries;
		TSharedPtr<STreeView<FMoveTreeNodeRef>> TreeView;
		/** The normal text style with a font 1pt smaller. Rows refer to it, so it lives as long as the tree. */
		FTextBlockStyle MessageStyle;
	};

	/**
	 * Asks whether to move with or without forwarding. With Issues, which prevent forwarding for every file, only lists
	 * them, and offers to compile all Verse packages from source behind those that need a full build. Otherwise shows Tree,
	 * the moved folders and files with the messages about them, unless it's a single file without messages. Moving with
	 * forwarding is only enabled with bHasForwardableDefinitions.
	 */
	static EMoveChoice ShowMoveDialog(const FMoveTree& Tree, const TArray<FMoveIssue>& Issues, const bool bHasForwardableDefinitions)
	{
		const TSharedRef<FMoveTreeFileNode>& Root = Tree.Root;
		// The Compile button closes the dialog, which only knows its own buttons' choices.
		const TSharedRef<bool> bCompileRequested = MakeShared<bool>(false);
		const TSharedRef<TWeakPtr<SCustomDialog>> WeakDialog = MakeShared<TWeakPtr<SCustomDialog>>();

		const bool bBlocked = !Issues.IsEmpty();
		TSharedPtr<SMoveMessageTree> MessageTree;
		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.AutoWrapText(true)
				.Text(LOCTEXT("MoveMessage", "Moving Verse files between modules or plugins may break references. The editor can leave forwarding definitions behind to keep references working until they are fixed."))
			];

		const bool bShowsTree = !bBlocked && !Root->GetChildren().IsEmpty();
		if (bBlocked)
		{
			const FSeverityIcon Icon = GetSeverityIcon(EMoveMessageSeverity::BlockingFile);
			auto AddIssue = [&Content, &Icon, &bCompileRequested, &WeakDialog](const FMoveIssue& Issue)
			{
				TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Top)
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SImage)
						.Image(Icon.Brush)
						.ColorAndOpacity(Icon.Color)
						.ToolTipText(Icon.ToolTip)
					];
				// Read-only editable text, so the issue can be selected and copied.
				const TSharedRef<SWidget> IssueText = SNew(SMultiLineEditableText)
					.IsReadOnly(true)
					.AutoWrapText(true)
					.Text(Issue.Text);
				if (Issue.bNeedsFullBuild)
				{
					// The issue keeps its width, so the button follows it, and wraps if the row is too narrow for both.
					Row->AddSlot()
						.FillContentWidth(0.0f, 1.0f)
						[
							IssueText
						];
					Row->AddSlot()
						.AutoWidth()
						.VAlign(VAlign_Top)
						.Padding(8.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SButton)
							.Text(LOCTEXT("CompileButton", "Compile"))
							.ToolTipText(LOCTEXT("CompileButtonTooltip", "Compile all Verse packages from source, also the unchanged ones an incremental build skips, then check the move again. Takes longer than an incremental build."))
							.OnClicked_Lambda([bCompileRequested, WeakDialog]()
							{
								*bCompileRequested = true;
								if (const TSharedPtr<SCustomDialog> Dialog = WeakDialog->Pin())
								{
									Dialog->RequestDestroyWindow();
								}
								return FReply::Handled();
							})
						];
				}
				else
				{
					Row->AddSlot()
						.FillWidth(1.0f)
						[
							IssueText
						];
				}
				Content->AddSlot()
					.AutoHeight()
					.Padding(0.0f, 8.0f, 0.0f, 0.0f)
					[
						Row
					];
			};
			for (const FMoveIssue& Issue : Issues)
			{
				AddIssue(Issue);
			}
		}
		else if (bShowsTree)
		{
			Content->AddSlot()
				.FillHeight(1.0f)
				.Padding(0.0f, 12.0f, 0.0f, 0.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
					.Padding(8.0f)
					[
						SAssignNew(MessageTree, SMoveMessageTree, Root)
					]
				];
		}

		// Expand All and Collapse All sit at the left of the dialog's buttons, if a moved folder is shown in a tree.
		TSharedRef<SWidget> TreeButtons = SNullWidget::NullWidget;
		if (MessageTree && Root->AsDir())
		{
			auto MakeTreeButton = [&MessageTree](const FText& Label, const FText& ToolTip, const bool bExpand) -> TSharedRef<SWidget>
			{
				return SNew(SButton)
					.Text(Label)
					.ToolTipText(ToolTip)
					.OnClicked_Lambda([WeakTree = TWeakPtr<SMoveMessageTree>(MessageTree), bExpand]()
					{
						if (const TSharedPtr<SMoveMessageTree> Tree = WeakTree.Pin())
						{
							Tree->SetAllExpanded(bExpand);
						}
						return FReply::Handled();
					});
			};
			TreeButtons = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					MakeTreeButton(LOCTEXT("ExpandAllButton", "Expand All"), LOCTEXT("ExpandAllButtonTooltip", "Expand every folder and file in the tree."), true)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					MakeTreeButton(LOCTEXT("CollapseAllButton", "Collapse All"), LOCTEXT("CollapseAllButtonTooltip", "Collapse every folder and file in the tree."), false)
				];
		}

		SCustomDialog::FButton MoveAndForwardButton = SCustomDialog::FButton(LOCTEXT("MoveAndForwardButton", "Move and Forward"))
			.SetPrimary(true)
			.SetIsEnabled(bHasForwardableDefinitions)
			.SetToolTipText(bHasForwardableDefinitions
				? LOCTEXT("MoveAndForwardTooltip", "Move the files and leave forwarding definitions to the new location behind.")
				: LOCTEXT("MoveAndForwardUnavailableTooltip", "No definition can be forwarded because of the issues above."));
		// Otherwise the dialog focuses its last primary button, Move.
		if (bHasForwardableDefinitions)
		{
			MoveAndForwardButton.SetFocus();
		}

		TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
			.Title(LOCTEXT("MoveDialogTitle", "Move Verse Files"))
			.HAlignContent(HAlign_Fill)
			.VAlignContent(VAlign_Fill)
			.UseScrollBox(false)
			.RootPadding(FMargin(16.0f))
			// Without the default left inset, the buttons line up with both edges of the content.
			.ButtonAreaPadding(FMargin(0.0f, 16.0f, 0.0f, 0.0f))
			// A client size makes the dialog resizable.
			.ClientSize(bShowsTree ? FVector2D(760.0f, 440.0f) : FVector2D(560.0f, 200.0f))
			.Content()
			[
				Content
			]
			.BeforeButtons()
			[
				TreeButtons
			]
			.Buttons({
				MoveAndForwardButton,
				SCustomDialog::FButton(LOCTEXT("MoveButton", "Move"))
					.SetPrimary(true)
					.SetToolTipText(LOCTEXT("MoveTooltip", "Move the files.")),
				SCustomDialog::FButton(LOCTEXT("CancelButton", "Cancel")).SetButtonRole(SCustomDialog::EButtonRole::Cancel)
			});
		*WeakDialog = Dialog;

		const int32 ButtonIndex = Dialog->ShowModal();
		if (*bCompileRequested)
		{
			return EMoveChoice::CompileNonIncremental;
		}
		switch (ButtonIndex)
		{
		case 0:  return EMoveChoice::MoveAndForward;
		case 1:  return EMoveChoice::Move;
		default: return EMoveChoice::Cancel;
		}
	}

	/**
	 * The entry of the folder or file at Path, for a folder with entries for every folder and file in it, without forwarding
	 * yet. Like PerformItemMove, a folder move takes every folder and file on disk along, not just the ones in the explorer.
	 * Must run before the move.
	 */
	static TSharedRef<FMoveTreeFileNode> CollectNodes(const FString& Path, const bool bIsDirectory)
	{
		FString Name = FPaths::GetCleanFilename(Path);
		if (!bIsDirectory)
		{
			return MakeShared<FMoveTreeFile>(MoveTemp(Name));
		}

		TSharedRef<FMoveTreeDir> Dir = MakeShared<FMoveTreeDir>(MoveTemp(Name));
		auto Visitor = [&Dir](const TCHAR* ChildPath, const bool bIsChildDirectory)
		{
			Dir->AddChild(CollectNodes(ChildPath, bIsChildDirectory));
			return true;
		};
		if (!IFileManager::Get().IterateDirectory(*Path, Visitor))
		{
			UE_LOGF(LogVerseExplorer, Error, "Couldn't read the folder \"%ls\". Its files aren't moved when moving with forwarding definitions.", *Path);
		}
		return Dir;
	}

	/**
	 * The tree of the folders and files a move of Item to NewDiskPath relocates, with the contents of the files that get a
	 * forwarding file, and for the move dialog either the issues that prevent forwarding for every file or the messages
	 * about leaving forwarding definitions behind, on the tree's folders and files. The files' contents aren't gathered if
	 * there are issues for every file. OutIssues gets the issues that prevent forwarding for every file; the build lacking
	 * data forwarding needs is the only one a build of all packages resolves, and the last. Unset if forwarding doesn't
	 * apply to the move. Must run before the move.
	 */
	static TOptional<FMoveTree> PrepareForwarding(const TSharedRef<FVerseExplorerItem>& Item, const FString& NewDiskPath, TArray<FMoveIssue>& OutIssues)
	{
		FString OldFolderPath = FPaths::GetPath(Item->DiskPath);
		FString NewFolderPath = FPaths::GetPath(NewDiskPath);
		FString NewName = FPaths::GetCleanFilename(NewDiskPath);
		if (FPaths::IsSamePath(OldFolderPath, NewFolderPath))
		{
			// If the path hasn't changed, for files there's no forwarding needed because their names are not part of the definitions.
			// For folders/modules there's forwarding needed if they are being renamed.
			if (Item->IsFile() || FPaths::GetCleanFilename(Item->DiskPath).Equals(NewName, ESearchCase::CaseSensitive))
			{
				return {};
			}
		}

		const TSharedPtr<IPlugin> OldPlugin = UE::Verse::FindPluginContainingPath(Item->DiskPath);
		const TSharedPtr<IPlugin> NewPlugin = UE::Verse::FindPluginContainingPath(NewDiskPath);
		if (!OldPlugin || !NewPlugin || OldPlugin->GetVersePath().IsEmpty() || NewPlugin->GetVersePath().IsEmpty())
		{
			return {};
		}

		// 1. The moved folders and files, in the tree that shows them. Only Verse files have definitions to forward.
		TOptional<FMoveTree> Result;
		FMoveTree& Tree = Result.Emplace(MoveTemp(OldFolderPath), MoveTemp(NewFolderPath), MoveTemp(NewName), CollectNodes(Item->DiskPath, !Item->IsFile()));
		if (!Tree.HoldsVerseFiles())
		{
			return {};
		}

		// 2. Issues that block forwarding for every file, as far as they are known without the build.
		// The new location has no build yet, so its modules are derived from its folders, which .vmodule files can override.
		if (Tree.AnyFile([](const FMoveTreeFile& File) { return File.HasExtension(TEXT("vmodule")); })
			|| HasModuleFileOnPath(*OldPlugin, Item->IsFile() ? Tree.OldFolderPath : Item->DiskPath)
			|| HasModuleFileOnPath(*NewPlugin, Tree.NewFolderPath))
		{
			OutIssues.Add({ LOCTEXT("ForwardingUnavailableModuleFiles", "Legacy .vmodule files are not supported.") });
		}
		if (OldPlugin != NewPlugin && !CanVerseReference(OldPlugin.ToSharedRef(), NewPlugin.ToSharedRef()))
		{
			OutIssues.Add({ FText::Format(LOCTEXT("ForwardingUnavailableDependency", "Missing plugin dependency: \"{0}\" on \"{1}\""), GetPluginDisplayText(*OldPlugin), GetPluginDisplayText(*NewPlugin)) });
		}
		if (!OutIssues.IsEmpty())
		{
			return Result;
		}

		// Without a usable build, no file can be forwarded.
		FText BuildError;
		if (!UE::Verse::HasUsableBuild(&BuildError))
		{
			OutIssues.Add({ MoveTemp(BuildError), /*bNeedsFullBuild*/ true });
			return Result;
		}

		// The build lacks the analysis of the files of a package it built from its digest, and its internal modules, which
		// decide whether the old modules can access the new ones. For a package that changed since, they may not match the
		// sources anymore. The packages of all moved files matter, and the new one. A build of all packages provides what's
		// missing.
		TArray<FString> PackagePaths{ NewDiskPath };
		Tree.ForEachVerseFile([&PackagePaths](const FMoveTreeFile&, const FStringView OldPath, FStringView, bool)
		{
			PackagePaths.Emplace(OldPath);
		});
		if (!UE::Verse::IsBuildCurrentFor(PackagePaths))
		{
			OutIssues.Add({ LOCTEXT("MissingBuildData", "Missing build data. Non-incremental build required."), /*bNeedsFullBuild*/ true });
			return Result;
		}

		// The issue, if any, that the old module, which keeps the forwarding file, can't access the new one.
		auto GetAccessIssue = [&NewPlugin](const FString& OldScopeVersePath, const FString& NewScopeVersePath) -> FText
		{
			FText AccessError;
			const TOptional<bool> bCanAccess = UE::Verse::CanAccessModule(NewPlugin->GetVersePath(), NewScopeVersePath, OldScopeVersePath, &AccessError);
			if (!bCanAccess.IsSet())
			{
				return AccessError;
			}
			return *bCanAccess ? FText() : FText::Format(LOCTEXT("ForwardingUnavailableAccess", "Target folder module is internal: \"{0}\""), FText::FromString(NewScopeVersePath));
		};

		// The folder the item moves into holds every new module, so its issues block forwarding for every file. For a moved
		// file, its module is the new one.
		const FString OldModuleVersePath = Item->IsFile() ? UE::Verse::GetFolderScopeVersePath(Item->DiskPath) : UE::Verse::GetFolderModuleVersePath(Item->DiskPath);
		const FString TargetModuleVersePath = UE::Verse::GetFolderScopeVersePath(NewDiskPath);
		// Verse doesn't allow a definition to share its name with one in an enclosing module. Forwarding definitions are
		// qualified, which lets them share a name with their target in an enclosing module, but a target moved into a
		// module below the forwarding file would itself share its name with the forwarding definition. Only a moved file
		// can end up there: a folder can't move into itself.
		if (Item->IsFile() && UE::Verse::IsSameOrBelowVersePath(TargetModuleVersePath, OldModuleVersePath))
		{
			OutIssues.Add({ FText::Format(LOCTEXT("ForwardingUnavailableNested", "Target module \"{0}\" is inside the old module \"{1}\""),
				FText::FromString(TargetModuleVersePath), FText::FromString(OldModuleVersePath)) });
			return Result;
		}
		if (const FText TargetAccessIssue = GetAccessIssue(OldModuleVersePath, TargetModuleVersePath); !TargetAccessIssue.IsEmpty())
		{
			OutIssues.Add({ TargetAccessIssue });
			return Result;
		}
		// The forwarding definitions keep the references to the old module working, which they only can where code reaches
		// the new module too. For a moved folder, that's the folder at its new location.
		const FString NewModuleVersePath = Item->IsFile() ? TargetModuleVersePath : UE::Verse::GetFolderModuleVersePath(NewDiskPath);
		if (!UE::Verse::IsAtLeastAsAccessible(NewModuleVersePath, OldModuleVersePath))
		{
			OutIssues.Add({ LOCTEXT("ForwardingUnavailableLessAccessible", "The target module is less accessible than the old one.") });
			return Result;
		}

		// 3. Folders whose new module the old one can't access. In a folder move, the files of a folder share their old and new
		// module, so the issue is shown on the folder, which then shows nothing else, and blocks everything in it. Access to
		// a folder's new module takes access to those of the folders holding it, so the folders in a blocked folder aren't
		// checked. Only the folders with Verse files in them, or below them, have modules to check.
		Tree.ForEachFolderAndFile([&GetAccessIssue](IMoveTreeNode& Entry, const FStringView OldPath, const FStringView NewPath, const bool bBlocked)
		{
			FMoveTreeDir* Folder = Entry.AsDir();
			if (!Folder || bBlocked || !FMoveTree::HoldsVerseFiles(Entry))
			{
				return;
			}
			const FText AccessIssue = GetAccessIssue(UE::Verse::GetFolderModuleVersePath(FString(OldPath)), UE::Verse::GetFolderModuleVersePath(FString(NewPath)));
			if (!AccessIssue.IsEmpty())
			{
				Folder->AddMessage(EMoveMessageSeverity::BlockingFile, AccessIssue);
			}
		});

		// 4. The files' contents, from the build. A blocked file gets no forwarding file, but the declarations of the other
		// files may refer to its definitions, so the names of those are gathered.
		TArray<FVerseFileQuery> VerseFiles;
		Tree.ForEachVerseFile([&VerseFiles](const FMoveTreeFile&, const FStringView OldPath, FStringView, const bool bBlocked)
		{
			VerseFiles.Add({ FString(OldPath), bBlocked });
		});
		TArray<FVerseFileContents> FileContents;
		FVerseFileContentsErrors Errors;
		if (!UE::Verse::GetFileContents(VerseFiles, FileContents, &Errors))
		{
			// The build lacks the analysis of the files it didn't compile from source, such as those newer than the build. A
			// build of all packages provides it for every file at once.
			OutIssues.Add({ MoveTemp(Errors.BuildError), /*bNeedsFullBuild*/ true });
			return Result;
		}
		// 5. Files whose contents couldn't be gathered, and the definitions that can't be forwarded from the new location, in
		// the files that have contents, blocked or not. The results are in the order of the walk that gathered the paths.
		int32 VerseFileIndex = 0;
		Tree.ForEachVerseFile([&VerseFileIndex, &Errors, &FileContents](FMoveTreeFile& VerseFile, FStringView, const FStringView NewPath, const bool bBlocked)
		{
			const int32 Index = VerseFileIndex++;
			if (!Errors.ContentErrors[Index].IsEmpty())
			{
				if (!bBlocked)
				{
					VerseFile.AddMessage(EMoveMessageSeverity::BlockingFile, Errors.ContentErrors[Index]);
				}
				return;
			}

			VerseFile.GetContents() = MoveTemp(FileContents[Index]);
			// Check if the forwarding file can import the new scope without its definitions becoming ambiguous with their targets.
			const FString NewScopeVersePath = UE::Verse::GetFolderScopeVersePath(FString(NewPath));
			const auto IsNewScope = [&NewScopeVersePath](const FString& UsingPath) { return UsingPath.Equals(NewScopeVersePath, ESearchCase::CaseSensitive); };
			for (FVerseFileDefinition& Definition : VerseFile.GetContents().Definitions)
			{
				if (Definition.bForwardable && Definition.DeclarationUsingPaths.ContainsByPredicate(IsNewScope))
				{
					Definition.bForwardable = false;
					Definition.Reason = FText::Format(LOCTEXT("DeclarationNeedsNewScope", "refers to names from \"{0}\"."), FText::FromString(NewScopeVersePath));
				}
			}
		});

		// All issues that block a file are known now. A blocked file gets no forwarding file, and its contents are names only,
		// so for the other files none of its definitions are forwarded.
		TArray<FVerseFileContents*> AllContents;
		Tree.ForEachVerseFile([&AllContents](FMoveTreeFile& VerseFile, FStringView, FStringView, bool)
		{
			AllContents.Add(&VerseFile.GetContents());
		});
		UE::Verse::ExcludeDefinitionsWithUnresolvableDeclarations(AllContents);

		// 6. The other messages, which depend on what is forwarded. Files without blocking issues that forward a definition get
		// a forwarding file. Other old files are deleted, since their forwarding file would only hold comments. A blocked file
		// loses its contents, so it gets no forwarding file even for definitions that are forwardable.
		Tree.ForEachVerseFile([](FMoveTreeFile& VerseFile, FStringView, FStringView, const bool bBlocked)
		{
			if (bBlocked)
			{
				VerseFile.GetContents() = FVerseFileContents();
				return;
			}

			if (VerseFile.GetContents().Definitions.IsEmpty())
			{
				VerseFile.AddMessage(EMoveMessageSeverity::Info, LOCTEXT("FileWithoutDefinitions", "File contains no definitions."));
			}

			for (const FVerseFileDefinition& Definition : VerseFile.GetContents().Definitions)
			{
				if (Definition.bPlacedByMove)
				{
					VerseFile.AddMessage(EMoveMessageSeverity::Info,
						FText::Format(LOCTEXT("DefinitionPlacedByMove", "\"{0}\" will not be forwarded, because it was placed by a previous move."), FText::FromString(Definition.Name)));
				}
				else if (!Definition.bForwardable && !Definition.bIsPublic)
				{
					// Being internal already rules out forwarding, whatever else the definition is.
					VerseFile.AddMessage(EMoveMessageSeverity::Warning,
						FText::Format(LOCTEXT("DefinitionNotPublic", "\"{0}\" will not be forwarded, because it is not public."), FText::FromString(Definition.Name)));
				}
				else if (!Definition.bForwardable)
				{
					VerseFile.AddMessage(EMoveMessageSeverity::Warning,
						FText::Format(LOCTEXT("DefinitionNotForwardable", "\"{0}\" will not be forwarded, because it {1}"), FText::FromString(Definition.Name), Definition.Reason));
				}
				else
				{
					VerseFile.AddMessage(EMoveMessageSeverity::Forwardable,
						FText::Format(LOCTEXT("DefinitionForwardable", "\"{0}\" will be forwarded."), FText::FromString(Definition.Name)));
				}
			}
		});

		// 7. Sort. The children were added in the order they were found, see FMoveTreeFileNode::SortChildren for their order.
		Tree.Root->SortChildren();
		return Result;
	}
}

// ============================================================================
// Construct / Destruct
// ============================================================================

void SVerseExplorer::Construct(const FArguments& InArgs)
{
	OnVerseFilesChanged = InArgs._OnVerseFilesChanged;
	OnRebuildRequested = InArgs._OnRebuildRequested;
	OnNewTemplateRequested = InArgs._OnNewTemplateRequested;
	OnInvalidateCachedPackages = InArgs._OnInvalidateCachedPackages;
	OnFileActivated = InArgs._OnFileActivated;

	bHideEmptyDirs = USolEditorUserSettings::GetHideEmptyDirsInVerseExplorer();

	for (const FString& PathString : USolEditorUserSettings::GetVerseExplorerExpandedPaths())
	{
		ExpandedPaths.AddUnique(FName(*PathString));
	}
	bHasSavedExpansionState = USolEditorUserSettings::GetVerseExplorerHasSavedExpansionState();

	// Subscribe to Asset Registry verse file events
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		OnVerseAddedHandle = AssetRegistry->OnVerseAdded().AddSP(this, &SVerseExplorer::OnVerseFileAdded);
		OnVerseRemovedHandle = AssetRegistry->OnVerseRemoved().AddSP(this, &SVerseExplorer::OnVerseFileRemoved);
	}

	// Subscribe to source control state changes
#if WITH_EDITOR
	ISourceControlModule& SCCModule = ISourceControlModule::Get();
	SourceControlStateChangedHandle = SCCModule.GetProvider().RegisterSourceControlStateChanged_Handle(
		FSourceControlStateChanged::FDelegate::CreateSP(this, &SVerseExplorer::OnSourceControlStateChanged));
	SourceControlProviderChangedHandle = SCCModule.RegisterProviderChanged(
		FSourceControlProviderChanged::FDelegate::CreateSP(this, &SVerseExplorer::OnSourceControlProviderChanged));
#endif

	ChildSlot
	[
		SNew(SVerticalBox)

		// Toolbar: search box + hide-empty-dirs toggle
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SSearchBox)
				.HintText(LOCTEXT("SearchHint", "Search..."))
				.ToolTipText(LOCTEXT("SearchTooltip", "Type to filter files. Press Enter to select the first match."))
				.OnTextChanged(this, &SVerseExplorer::OnSearchTextChanged)
				.OnTextCommitted(this, &SVerseExplorer::OnSearchTextCommitted)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.Padding(FMargin(4.0f, 0.0f))
				.IsChecked(this, &SVerseExplorer::GetHideEmptyDirsCheckState)
				.OnCheckStateChanged(this, &SVerseExplorer::OnHideEmptyDirsToggled)
				.ToolTipText(LOCTEXT("HideEmptyDirsTooltip", "Hide directories that contain no .verse files"))
				[
					SNew(STextBlock)
					.Text(LOCTEXT("HideEmptyDirs", "Hide Empty Dirs"))
				]
			]
		]

		// Tree view
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(TreeView, STreeView<TSharedPtr<FVerseExplorerItem>>)
			.TreeItemsSource(&RootItems)
			.OnGenerateRow(this, &SVerseExplorer::OnGenerateRow)
			.OnGetChildren(this, &SVerseExplorer::OnGetChildren)
			.OnMouseButtonDoubleClick(this, &SVerseExplorer::OnItemDoubleClicked)
			.OnExpansionChanged(this, &SVerseExplorer::OnExpansionChanged)
			.OnContextMenuOpening(this, &SVerseExplorer::OnContextMenuOpening)
			.SelectionMode(ESelectionMode::Single)
		]
	];
}

SVerseExplorer::~SVerseExplorer()
{
	if (bExpansionStateDirty)
	{
		PersistExpansionStateToSettings();
	}

	// Unsubscribe from Asset Registry events
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		if (OnVerseAddedHandle.IsValid())
		{
			AssetRegistry->OnVerseAdded().Remove(OnVerseAddedHandle);
		}
		if (OnVerseRemovedHandle.IsValid())
		{
			AssetRegistry->OnVerseRemoved().Remove(OnVerseRemovedHandle);
		}
	}

	// Unsubscribe from source control events
#if WITH_EDITOR
	if (ISourceControlModule* SCCModule = ISourceControlModule::GetPtr())
	{
		if (SourceControlStateChangedHandle.IsValid())
		{
			SCCModule->GetProvider().UnregisterSourceControlStateChanged_Handle(SourceControlStateChangedHandle);
		}
		if (SourceControlProviderChangedHandle.IsValid())
		{
			SCCModule->UnregisterProviderChanged(SourceControlProviderChangedHandle);
		}
	}
#endif
}

// ============================================================================
// Public API
// ============================================================================

void SVerseExplorer::SetProjectName(const FString& InProjectName)
{
	ProjectName = InProjectName;
	// Note: does not rebuild — call SetWorkspaceFolders after to trigger rebuild
}

void SVerseExplorer::SetWorkspaceFolders(
	const TArray<FVerseWorkspaceFolder>& InFolders,
	const TArray<FString>& InContentDirs)
{
	// Normalize all incoming paths to absolute so every downstream consumer
	// (SCC, file explorer, clipboard, file ops) gets correct paths.
	TArray<FString> NormalizedContentDirs;
	NormalizedContentDirs.Reserve(InContentDirs.Num());
	for (const FString& Dir : InContentDirs)
	{
		NormalizedContentDirs.Add(FPaths::ConvertRelativePathToFull(Dir));
	}

	TArray<FVerseWorkspaceFolder> NormalizedFolders;
	NormalizedFolders.Reserve(InFolders.Num());
	for (const FVerseWorkspaceFolder& Folder : InFolders)
	{
		NormalizedFolders.Add({ Folder.Name, FPaths::ConvertRelativePathToFull(Folder.DiskPath), Folder.VersePath, Folder.bIsReadOnly });
	}

	// If no workspace folders provided (before first build), create entries from content dirs
	if (NormalizedFolders.Num() == 0)
	{
		for (const FString& ContentDir : NormalizedContentDirs)
		{
			NormalizedFolders.Add({FPaths::GetCleanFilename(ContentDir), ContentDir, FString()});
		}
	}

	if (NormalizedFolders == WorkspaceFolders
		&& NormalizedContentDirs == ContentDirs
		&& ProjectName == LastBuiltProjectName)
	{
		return;
	}

	ContentDirs = MoveTemp(NormalizedContentDirs);
	WorkspaceFolders = MoveTemp(NormalizedFolders);
	RebuildTree();
}

TArray<FString> SVerseExplorer::GetSelectedItemPaths() const
{
	TArray<FString> Paths;
	if (TreeView.IsValid())
	{
		TArray<TSharedPtr<FVerseExplorerItem>> SelectedItems = TreeView->GetSelectedItems();
		for (const TSharedPtr<FVerseExplorerItem>& Item : SelectedItems)
		{
			if (Item.IsValid())
			{
				Paths.Add(Item->DiskPath);
			}
		}
	}
	return Paths;
}

void SVerseExplorer::SetOnFileActivated(FOnVerseFileActivated InOnFileActivated)
{
	OnFileActivated = MoveTemp(InOnFileActivated);
}

// ============================================================================
// Tree Building
// ============================================================================

void SVerseExplorer::RebuildTree()
{
	LastBuiltProjectName = ProjectName;

	// ExpandedPaths is the source of truth and is maintained incrementally by
	// OnExpansionChanged. It is deliberately NOT recomputed from the live TreeView
	// here: at startup the Asset Registry populates project content asynchronously,
	// so a rebuild can run while project folders are absent from the tree. Rebuilding
	// the set from the partial tree would drop those still-collapsed paths.
	InlineEditableTextBlocks.Empty();
	RootItems.Empty();

	// Create project root item that wraps all folders
	TSharedPtr<FVerseExplorerItem> ProjectRoot = MakeShared<FVerseExplorerItem>();
	ProjectRoot->DisplayName = ProjectName.IsEmpty() ? TEXT("Project") : ProjectName;
	ProjectRoot->ItemType = EVerseExplorerItemType::ProjectRoot;
	ProjectRoot->bIsContentRoot = true;

	for (const FVerseWorkspaceFolder& Folder : WorkspaceFolders)
	{
		if (Folder.DiskPath.IsEmpty())
		{
			continue;
		}

		// Check if this is a user content dir (editable) or a read-only package
		const bool bIsContentDir = ContentDirs.Contains(Folder.DiskPath);

		TSharedPtr<FVerseExplorerItem> FolderItem;

		FolderItem = BuildTreeForContentDir(Folder.DiskPath);
		if (FolderItem.IsValid() && !bIsContentDir)
		{
			FolderItem->ItemType = EVerseExplorerItemType::ContentDirectory;
		}

		if (!FolderItem.IsValid())
		{
			continue;
		}

		FolderItem->bIsContentRoot = true;
		FolderItem->Parent = ProjectRoot;

		FolderItem->VersePath = Folder.VersePath;
		FolderItem->DisplayName = Folder.Name;
		FolderItem->bIsReadOnly = Folder.bIsReadOnly;

		PostProcessTreeRecursive(FolderItem);
		ProjectRoot->Children.Add(FolderItem);
	}

	if (ProjectRoot->Children.Num() > 0)
	{
		RootItems.Add(ProjectRoot);
	}

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();

		// On first load (no expansion state ever saved), auto-expand the project root
		if (!bHasSavedExpansionState)
		{
			TreeView->SetItemExpansion(ProjectRoot, true);
		}
	}

	RestoreExpansionState();
}

TSharedPtr<FVerseExplorerItem> SVerseExplorer::BuildTreeForContentDir(const FString& ContentDir)
{
	// Convert content dir disk path to a package path for AR query
	FString PackagePath;
	if (!FPackageName::TryConvertFilenameToLongPackageName(ContentDir, PackagePath))
	{
		// If conversion fails, try using the content dir directly as a mount point name
		PackagePath = ContentDir;
	}

	// Strip trailing slash
	while (PackagePath.EndsWith(TEXT("/")))
	{
		PackagePath.LeftChopInline(1);
	}

	TArray<FName> VerseFiles;
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		AssetRegistry->GetVerseFilesByPath(FName(*PackagePath), VerseFiles, /*bRecursive=*/true);
	}

	// Create root item for this content dir
	TSharedPtr<FVerseExplorerItem> Root = MakeShared<FVerseExplorerItem>();
	Root->DisplayName = FPaths::GetCleanFilename(ContentDir);
	Root->Path = FName(*PackagePath);
	Root->DiskPath = ContentDir;
	Root->ItemType = EVerseExplorerItemType::Directory;

	// Build tree from the flat list of verse file paths
	for (const FName& FilePath : VerseFiles)
	{
		const FString FilePathStr = FilePath.ToString();

		// Get relative path under the package root
		FString RelativePath = FilePathStr;
		if (RelativePath.StartsWith(PackagePath))
		{
			RelativePath.RightChopInline(PackagePath.Len());
			if (RelativePath.StartsWith(TEXT("/")))
			{
				RelativePath.RightChopInline(1);
			}
		}

		if (RelativePath.IsEmpty())
		{
			continue;
		}

		// Split into directory parts + filename
		FString DirectoryPart = FPaths::GetPath(RelativePath);
		FString FileName = FPaths::GetCleanFilename(RelativePath);

		// Find or create the parent directory chain
		TSharedPtr<FVerseExplorerItem> ParentDir = Root;
		if (!DirectoryPart.IsEmpty())
		{
			ParentDir = FindOrCreateDirectoryItem(Root, DirectoryPart);
		}

		// Create the file item
		TSharedPtr<FVerseExplorerItem> FileItem = MakeShared<FVerseExplorerItem>();
		FileItem->DisplayName = FileName;
		FileItem->Path = FilePath;
		FileItem->Parent = ParentDir;

		// Determine file type from extension
		if (FileName.EndsWith(TEXT(".vmodule")))
		{
			FileItem->ItemType = EVerseExplorerItemType::ModuleFile;

			// Mark the parent directory as a content directory
			if (ParentDir.IsValid() && ParentDir != Root)
			{
				ParentDir->ItemType = EVerseExplorerItemType::ContentDirectory;
			}
		}
		else
		{
			FileItem->ItemType = EVerseExplorerItemType::VerseFile;
		}

		// Resolve disk path: convert AR path back to filesystem path
		FString DiskPath;
		if (FPackageName::TryConvertLongPackageNameToFilename(FPaths::GetPath(FilePathStr), DiskPath))
		{
			FileItem->DiskPath = FPaths::ConvertRelativePathToFull(DiskPath) / FileName;
		}
		else
		{
			// Fallback: construct from content dir + relative path
			FileItem->DiskPath = ContentDir / RelativePath;
		}

		ParentDir->Children.Add(FileItem);
	}

	KickAsyncFilesystemScan(Root, ContentDir, PackagePath);

	return Root;
}

namespace
{
	bool ShouldSkipScannedSubDir(const FString& Name)
	{
		return Name.IsEmpty()
			|| Name.StartsWith(TEXT("."))
			|| Name.Equals(FPackagePath::GetExternalActorsFolderName())
			|| Name.Equals(FPackagePath::GetExternalObjectsFolderName())
			|| Name.Equals(TEXT("_INT"))
			|| Name.Equals(TEXT("Collections"))
			|| Name.Equals(TEXT("Developers"));
	}

	TSharedPtr<FVerseExplorerItem> FindChildByName(const TSharedPtr<FVerseExplorerItem>& Parent, const FString& Name)
	{
		for (const TSharedPtr<FVerseExplorerItem>& Child : Parent->Children)
		{
			if (Child.IsValid() && Child->DisplayName == Name)
			{
				return Child;
			}
		}
		return nullptr;
	}
}

void SVerseExplorer::ScanFsEntriesRecursive(const FString& DiskDir, const FString& PackagePath, TArray<TUniquePtr<FScannedFsNode>>& Out)
{
	IFileManager& FileManager = IFileManager::Get();
	const FString Wildcard = DiskDir / TEXT("*");

	TArray<FString> SubDirs;
	FileManager.FindFiles(SubDirs, *Wildcard, /*Files=*/false, /*Directories=*/true);
	for (const FString& SubDirName : SubDirs)
	{
		if (ShouldSkipScannedSubDir(SubDirName))
		{
			continue;
		}
		TUniquePtr<FScannedFsNode> Node = MakeUnique<FScannedFsNode>();
		Node->Name = SubDirName;
		Node->DiskPath = DiskDir / SubDirName;
		Node->PackagePath = PackagePath / SubDirName;
		Node->bIsFolder = true;
		ScanFsEntriesRecursive(Node->DiskPath, Node->PackagePath, Node->Children);
		Out.Add(MoveTemp(Node));
	}

	TArray<FString> Files;
	FileManager.FindFiles(Files, *Wildcard, /*Files=*/true, /*Directories=*/false);
	for (const FString& FileName : Files)
	{
		const bool bIsModule = FileName.EndsWith(TEXT(".vmodule"));
		if (!bIsModule && !FileName.EndsWith(TEXT(".verse")))
		{
			continue;
		}
		TUniquePtr<FScannedFsNode> Node = MakeUnique<FScannedFsNode>();
		Node->Name = FileName;
		Node->DiskPath = DiskDir / FileName;
		Node->PackagePath = PackagePath / FileName;
		Node->bIsModule = bIsModule;
		Out.Add(MoveTemp(Node));
	}
}

void SVerseExplorer::SpliceScannedNodesIntoTree(const TSharedPtr<FVerseExplorerItem>& Parent, const TArray<TUniquePtr<FScannedFsNode>>& Scanned)
{
	if (!Parent.IsValid())
	{
		return;
	}

	for (const TUniquePtr<FScannedFsNode>& Node : Scanned)
	{
		TSharedPtr<FVerseExplorerItem> Existing = FindChildByName(Parent, Node->Name);
		if (!Existing.IsValid())
		{
			Existing = MakeShared<FVerseExplorerItem>();
			Existing->DisplayName = Node->Name;
			Existing->Path = FName(*Node->PackagePath);
			Existing->DiskPath = Node->DiskPath;
			Existing->Parent = Parent;
			Existing->ItemType = Node->bIsFolder
				? EVerseExplorerItemType::Directory
				: (Node->bIsModule ? EVerseExplorerItemType::ModuleFile : EVerseExplorerItemType::VerseFile);
			Parent->Children.Add(Existing);
		}
		if (Node->bIsFolder)
		{
			SpliceScannedNodesIntoTree(Existing, Node->Children);
		}
	}
}

// The AR is hard-coded to not scan 'temp/' locations (where .digests live) + does not register empty folders
// Thus, we must rely on our own async file-scan to pick these items up
void SVerseExplorer::KickAsyncFilesystemScan(
	const TSharedPtr<FVerseExplorerItem>& FolderItem,
	const FString& DiskDir,
	const FString& PackagePath)
{
	if (!FolderItem.IsValid())
	{
		return;
	}

	TWeakPtr<SVerseExplorer> WeakThis = StaticCastSharedRef<SVerseExplorer>(AsShared());
	TWeakPtr<FVerseExplorerItem> WeakFolder = FolderItem;

	Async(EAsyncExecution::TaskGraph,
		[WeakThis, WeakFolder, DiskDir, PackagePath]()
		{
			TArray<TUniquePtr<FScannedFsNode>> ScannedNodes;
			ScanFsEntriesRecursive(DiskDir, PackagePath, ScannedNodes);

			AsyncTask(ENamedThreads::GameThread,
				[WeakThis, WeakFolder, ScannedNodes = MoveTemp(ScannedNodes)]() mutable
				{
					TSharedPtr<SVerseExplorer> Self = WeakThis.Pin();
					TSharedPtr<FVerseExplorerItem> Folder = WeakFolder.Pin();
					if (!Self.IsValid() || !Folder.IsValid())
					{
						return;
					}

					SpliceScannedNodesIntoTree(Folder, ScannedNodes);
					Self->PostProcessTreeRecursive(Folder);

					// Re-apply saved expansion: folders discovered only by this scan
					// (empty dirs, digest/temp locations) weren't in the tree when
					// RebuildTree restored expansion.
					Self->RestoreExpansionState();

					if (Self->TreeView.IsValid())
					{
						Self->TreeView->RequestTreeRefresh();
					}
				});
		});
}

TSharedPtr<FVerseExplorerItem> SVerseExplorer::FindOrCreateDirectoryItem(
	const TSharedPtr<FVerseExplorerItem>& Root,
	const FString& RelativePath)
{
	TArray<FString> Parts;
	RelativePath.ParseIntoArray(Parts, TEXT("/"), true);

	TSharedPtr<FVerseExplorerItem> Current = Root;
	FString AccumulatedPath = Root->Path.ToString();
	FString AccumulatedRelativePath;

	for (const FString& Part : Parts)
	{
		AccumulatedPath = AccumulatedPath / Part;
		AccumulatedRelativePath = AccumulatedRelativePath.IsEmpty() ? Part : (AccumulatedRelativePath / Part);

		// Check if child directory already exists
		TSharedPtr<FVerseExplorerItem> Found = Current->FindChildDirectory(Part);

		if (!Found.IsValid())
		{
			Found = MakeShared<FVerseExplorerItem>();
			Found->DisplayName = Part;
			Found->Path = FName(*AccumulatedPath);
			Found->ItemType = EVerseExplorerItemType::Directory;
			Found->Parent = Current;

			// Resolve disk path for directory
			FString DiskPath;
			if (FPackageName::TryConvertLongPackageNameToFilename(AccumulatedPath, DiskPath))
			{
				// TryConvertLongPackageNameToFilename may add a trailing slash
				while (DiskPath.EndsWith(TEXT("/")) || DiskPath.EndsWith(TEXT("\\")))
				{
					DiskPath.LeftChopInline(1);
				}
				Found->DiskPath = FPaths::ConvertRelativePathToFull(DiskPath);
			}
			else
			{
				Found->DiskPath = Root->DiskPath / AccumulatedRelativePath;
			}

			Current->Children.Add(Found);
		}

		Current = Found;
	}

	return Current;
}

void SVerseExplorer::PostProcessTreeRecursive(const TSharedPtr<FVerseExplorerItem>& Item)
{
	if (!Item.IsValid())
	{
		return;
	}

	// Workspace-folder roots have `bIsReadOnly` set by the caller from the descriptor; descendants inherit.
	if (!Item->bIsContentRoot)
	{
		if (TSharedPtr<FVerseExplorerItem> Parent = Item->Parent.Pin(); Parent.IsValid())
		{
			Item->bIsReadOnly = Parent->bIsReadOnly;
		}
	}

	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		PostProcessTreeRecursive(Child);
	}

	Item->SortChildren();

	// Children are finalized; refresh the memoized descendant flag bottom-up so it
	// reflects any nodes added by the async filesystem splice.
	Item->InvalidateHasVerseFileDescendantCache();
	Item->HasVerseFileDescendant();
}

// ============================================================================
// STreeView Callbacks
// ============================================================================

TSharedRef<ITableRow> SVerseExplorer::OnGenerateRow(
	TSharedPtr<FVerseExplorerItem> Item,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	const FSlateBrush* ItemIcon = GetIconForItem(Item);

	TSharedPtr<SInlineEditableTextBlock> InlineEditableText;

	TSharedRef<STableRow<TSharedPtr<FVerseExplorerItem>>> Row =
		SNew(STableRow<TSharedPtr<FVerseExplorerItem>>, OwnerTable)
		.OnDragDetected(FOnDragDetected::CreateSP(this, &SVerseExplorer::OnRowDragDetected, TWeakPtr<FVerseExplorerItem>(Item)))
		.OnCanAcceptDrop(this, &SVerseExplorer::OnRowCanAcceptDrop)
		.OnAcceptDrop(this, &SVerseExplorer::OnRowAcceptDrop)
		[
			SNew(SHorizontalBox)

			// Item icon
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SImage)
				.Image(ItemIcon)
				.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
			]

			// SCC status icon — no DesiredSizeOverride so the image naturally
			// takes zero space when the brush is nullptr (matching SSourceControlWidget pattern)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 2.0f, 0.0f)
			[
				SNew(SImage)
				.Image_Lambda([this, WeakItem = TWeakPtr<FVerseExplorerItem>(Item)]() -> const FSlateBrush*
				{
					TSharedPtr<FVerseExplorerItem> PinnedItem = WeakItem.Pin();
					if (PinnedItem.IsValid())
					{
						return GetSCCIconForItem(PinnedItem);
					}
					return nullptr;
				})
			]

			// Item name (inline editable for rename support)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SAssignNew(InlineEditableText, SInlineEditableTextBlock)
				.Text(TAttribute<FText>::CreateLambda([WeakItem = TWeakPtr<FVerseExplorerItem>(Item)]()
				{
					TSharedPtr<FVerseExplorerItem> PinnedItem = WeakItem.Pin();
					return PinnedItem.IsValid() ? FText::FromString(PinnedItem->DisplayName) : FText::GetEmpty();
				}))
				.HighlightText(TAttribute<FText>::CreateSP(this, &SVerseExplorer::GetSearchText))
				.IsReadOnly(true) // Start read-only; set to false when user initiates rename
				.OnTextCommitted(FOnTextCommitted::CreateSP(this, &SVerseExplorer::OnRenameCommitted, TWeakPtr<FVerseExplorerItem>(Item)))
				.ColorAndOpacity_Lambda([WeakItem = TWeakPtr<FVerseExplorerItem>(Item)]() -> FSlateColor
				{
					TSharedPtr<FVerseExplorerItem> PinnedItem = WeakItem.Pin();
					if (PinnedItem.IsValid() && PinnedItem->bIsReadOnly)
					{
						return FSlateColor::UseSubduedForeground();
					}
					return FSlateColor::UseForeground();
				})
			]
		];

	// Store the inline editable text block for rename access
	InlineEditableTextBlocks.Add(Item->Path, InlineEditableText);

	return Row;
}

FReply SVerseExplorer::OnRowDragDetected(const FGeometry& /*MyGeometry*/, const FPointerEvent& MouseEvent, TWeakPtr<FVerseExplorerItem> WeakItem)
{
	TSharedPtr<FVerseExplorerItem> Item = WeakItem.Pin();
	if (!Item.IsValid() || !MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		return FReply::Unhandled();
	}

	// Only non-root, editable items can be moved.
	if (Item->bIsContentRoot || Item->ItemType == EVerseExplorerItemType::ProjectRoot || Item->bIsReadOnly)
	{
		return FReply::Unhandled();
	}

	return FReply::Handled().BeginDragDrop(FVerseExplorerDragDropOp::New(Item));
}

TOptional<EItemDropZone> SVerseExplorer::OnRowCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone /*DropZone*/, TSharedPtr<FVerseExplorerItem> TargetItem)
{
	TSharedPtr<FVerseExplorerDragDropOp> Operation = DragDropEvent.GetOperationAs<FVerseExplorerDragDropOp>();
	if (!Operation.IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	const TSharedPtr<FVerseExplorerItem> DestDir = ResolveDropTargetDir(TargetItem);

	FText Reason;
	if (!CanMoveItemInto(Operation->DraggedItem, DestDir, Reason))
	{
		Operation->SetFeedback(/*bCanDrop=*/false, Reason);
		return TOptional<EItemDropZone>();
	}

	Operation->SetFeedback(/*bCanDrop=*/true, FText::Format(
		LOCTEXT("DragCopyOrMoveInto", "Copy or move into '{0}'"), FText::FromString(DestDir->DisplayName)));
	return EItemDropZone::OntoItem;
}

FReply SVerseExplorer::OnRowAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone /*DropZone*/, TSharedPtr<FVerseExplorerItem> TargetItem)
{
	TSharedPtr<FVerseExplorerDragDropOp> Operation = DragDropEvent.GetOperationAs<FVerseExplorerDragDropOp>();
	if (!Operation.IsValid())
	{
		return FReply::Unhandled();
	}

	const TSharedPtr<FVerseExplorerItem> DestDir = ResolveDropTargetDir(TargetItem);

	FText Reason;
	if (!CanMoveItemInto(Operation->DraggedItem, DestDir, Reason))
	{
		return FReply::Handled();
	}

	// Weak refs: a tree rebuild while the menu is open must not keep stale items alive.
	const TWeakPtr<FVerseExplorerItem> WeakItem = Operation->DraggedItem;
	const TWeakPtr<FVerseExplorerItem> WeakDestDir = DestDir;

	FMenuBuilder MenuBuilder(/*bCloseAfterSelection=*/true, TSharedPtr<FUICommandList>());
	MenuBuilder.BeginSection("DropOperations", FText::Format(
		LOCTEXT("DropOperationsLabel", "Drop into '{0}'"), FText::FromString(DestDir->DisplayName)));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("DropCopy", "Copy"),
		LOCTEXT("DropCopyTooltip", "Copy the item into this folder"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::DropMenu_Copy, WeakItem, WeakDestDir)));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("DropMove", "Move"),
		LOCTEXT("DropMoveTooltip", "Move the item into this folder"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::DropMenu_Move, WeakItem, WeakDestDir)));
	if (VerseExplorerForwarding::bOfferForwardingDefinitions)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("DropMoveAndForward", "Move and Forward"),
			LOCTEXT("DropMoveAndForwardTooltip", "Move the item into this folder and leave forwarding definitions behind at its old location"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::DropMenu_MoveAndForward, WeakItem, WeakDestDir)));
	}
	MenuBuilder.EndSection();

	FSlateApplication::Get().PushMenu(
		AsShared(),
		FWidgetPath(),
		MenuBuilder.MakeWidget(),
		DragDropEvent.GetScreenSpacePosition(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu));

	return FReply::Handled().EndDragDrop();
}

void SVerseExplorer::DropMenu_Copy(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir)
{
	const TSharedPtr<FVerseExplorerItem> Item = WeakItem.Pin();
	const TSharedPtr<FVerseExplorerItem> DestDir = WeakDestDir.Pin();

	FText Reason;
	if (!CanMoveItemInto(Item, DestDir, Reason))
	{
		return;
	}

	if (!ExecuteCopy(Item, DestDir))
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			FText::Format(LOCTEXT("CopyFailedBody", "Failed to copy '{0}' into '{1}'."),
				FText::FromString(Item->DisplayName), FText::FromString(DestDir->DisplayName)),
			LOCTEXT("CopyFailedTitle", "Copy Failed"));
	}
}

void SVerseExplorer::DropMenu_Move(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir)
{
	const TSharedPtr<FVerseExplorerItem> Item = WeakItem.Pin();
	const TSharedPtr<FVerseExplorerItem> DestDir = WeakDestDir.Pin();

	FText Reason;
	if (!CanMoveItemInto(Item, DestDir, Reason))
	{
		return;
	}

	if (ConfirmVersePathBreakingChange())
	{
		ExecuteMove(Item, DestDir);
	}
}

void SVerseExplorer::DropMenu_MoveAndForward(TWeakPtr<FVerseExplorerItem> WeakItem, TWeakPtr<FVerseExplorerItem> WeakDestDir)
{
	const TSharedPtr<FVerseExplorerItem> Item = WeakItem.Pin();
	const TSharedPtr<FVerseExplorerItem> DestDir = WeakDestDir.Pin();

	FText Reason;
	if (!CanMoveItemInto(Item, DestDir, Reason))
	{
		return;
	}

	RequestItemMove(Item, DestDir->DiskPath / FPaths::GetCleanFilename(Item->DiskPath));
}

void SVerseExplorer::OnGetChildren(
	TSharedPtr<FVerseExplorerItem> Item,
	TArray<TSharedPtr<FVerseExplorerItem>>& OutChildren)
{
	if (!Item.IsValid())
	{
		return;
	}

	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		if (PassesFilter(Child))
		{
			OutChildren.Add(Child);
		}
	}
}

void SVerseExplorer::OnItemDoubleClicked(TSharedPtr<FVerseExplorerItem> Item)
{
	if (!Item.IsValid())
	{
		return;
	}

	if (Item->IsFile())
	{
		OnFileActivated.ExecuteIfBound(Item->DiskPath, 0, 0);
	}
	else if (Item->IsDirectory())
	{
		// Toggle expansion
		if (TreeView.IsValid())
		{
			TreeView->SetItemExpansion(Item, !TreeView->IsItemExpanded(Item));
		}
	}
}

void SVerseExplorer::OnExpansionChanged(TSharedPtr<FVerseExplorerItem> Item, bool bIsExpanded)
{
	if (!Item.IsValid())
	{
		return;
	}

	if (bSuppressExpansionPersist)
	{
		return;
	}

	bool bChanged = false;
	if (bIsExpanded)
	{
		if (!ExpandedPaths.Contains(Item->Path))
		{
			ExpandedPaths.Add(Item->Path);
			bChanged = true;
		}
	}
	else
	{
		bChanged = ExpandedPaths.RemoveSingle(Item->Path) > 0;
	}

	if (bChanged)
	{
		bExpansionStateDirty = true;
		bHasSavedExpansionState = true;
	}
}

TSharedPtr<SWidget> SVerseExplorer::OnContextMenuOpening()
{
	TArray<TSharedPtr<FVerseExplorerItem>> SelectedItems;
	if (TreeView.IsValid())
	{
		SelectedItems = TreeView->GetSelectedItems();
	}

	if (SelectedItems.Num() == 0)
	{
		return nullptr;
	}

	const TSharedPtr<FVerseExplorerItem>& Item = SelectedItems[0];
	if (!Item.IsValid())
	{
		return nullptr;
	}

	FMenuBuilder MenuBuilder(/*bCloseAfterSelection=*/true, TSharedPtr<FUICommandList>());

	if (Item->IsDirectory())
	{
		MenuBuilder.BeginSection("ViewOperations", LOCTEXT("ViewOperationsLabel", "View"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("ExpandAll", "Expand All"),
			LOCTEXT("ExpandAllTooltip", "Expand this folder and all subfolders"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_ExpandAll, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CollapseAll", "Collapse All"),
			LOCTEXT("CollapseAllTooltip", "Collapse this folder and all subfolders"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_CollapseAll, Item)));
		MenuBuilder.EndSection();
	}

	if (Item->IsDirectory() && !Item->bIsReadOnly)
	{
		MenuBuilder.BeginSection("CreateOperations", LOCTEXT("CreateOperationsLabel", "Create"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateVerseFile", "Create Verse File"),
			LOCTEXT("CreateVerseFileTooltip", "Create a new .verse file in this directory"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_CreateVerseFile, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("CreateModule", "Create Module"),
			LOCTEXT("CreateModuleTooltip", "Create a new module directory here"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_CreateModule, Item)));
		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection("FileOperations", LOCTEXT("FileOperationsLabel", "File Operations"));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("OpenInFileExplorer", "Open in File Explorer"),
		LOCTEXT("OpenInFileExplorerTooltip", "Open this location in the OS file explorer"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_OpenInFileExplorer, Item)));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyPath", "Copy Path to Clipboard"),
		LOCTEXT("CopyPathTooltip", "Copy the file system path to the clipboard"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_CopyPath, Item)));

	if (Item->ItemType == EVerseExplorerItemType::ProjectRoot)
	{
		MenuBuilder.EndSection();
		return MenuBuilder.MakeWidget();
	}

	if (Item->IsFile())
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("OpenWithDefaultEditor", "Open with Default Editor"),
			LOCTEXT("OpenWithDefaultEditorTooltip", "Open this file with the system default application"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_OpenWithDefaultEditor, Item)));
	}

	FText RenameReason;
	const bool bCanRename = CanRenameItem(Item, FString(), RenameReason);
	const FCanExecuteAction CanRename = FCanExecuteAction::CreateLambda([bCanRename]() { return bCanRename; });
	MenuBuilder.AddMenuEntry(
		LOCTEXT("Rename", "Rename"),
		bCanRename ? LOCTEXT("RenameTooltip", "Rename this item") : RenameReason,
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_Rename, Item), CanRename));
	if (!Item->IsFile() && VerseExplorerForwarding::bOfferForwardingDefinitions)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("RenameAndForward", "Rename and Forward"),
			bCanRename ? LOCTEXT("RenameAndForwardTooltip", "Rename this folder and leave forwarding definitions behind at its old location") : RenameReason,
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_RenameAndForward, Item), CanRename));
	}
	MenuBuilder.AddMenuEntry(
		LOCTEXT("Delete", "Delete"),
		LOCTEXT("DeleteTooltip", "Delete this item"),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_Delete, Item)));

	MenuBuilder.EndSection();

#if WITH_EDITOR
	if (ISourceControlModule::Get().IsEnabled())
	{
		MenuBuilder.BeginSection("SourceControl", LOCTEXT("SourceControlLabel", "Revision Control"));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCCheckout", "Check Out"),
			LOCTEXT("SCCCheckoutTooltip", "Check out this file for editing"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCCheckout, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCAdd", "Mark for Add"),
			LOCTEXT("SCCAddTooltip", "Mark this file for addition to source control"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCAdd, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCDelete", "Mark for Delete"),
			LOCTEXT("SCCDeleteTooltip", "Mark this file for deletion in source control"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCDelete, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCRevert", "Revert"),
			LOCTEXT("SCCRevertTooltip", "Revert local changes to this file"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCRevert, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCDiff", "Diff Against Depot"),
			LOCTEXT("SCCDiffTooltip", "Open a diff view against the depot version"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCDiff, Item)));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SCCRefresh", "Refresh"),
			LOCTEXT("SCCRefreshTooltip", "Refresh source control state"),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SVerseExplorer::ContextMenu_SCCRefresh, Item)));
		MenuBuilder.EndSection();
	}
#endif

	return MenuBuilder.MakeWidget();
}

// ============================================================================
// Search & Filter
// ============================================================================

void SVerseExplorer::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;

	// Auto-expand all items when searching. This expansion is transient, so suppress
	// persistence — search-driven expansions must not be saved as user expansion state.
	if (!SearchText.IsEmpty())
	{
		TGuardValue<bool> SuppressGuard(bSuppressExpansionPersist, true);
		for (const TSharedPtr<FVerseExplorerItem>& Root : RootItems)
		{
			TFunction<void(const TSharedPtr<FVerseExplorerItem>&)> ExpandAll;
			ExpandAll = [this, &ExpandAll](const TSharedPtr<FVerseExplorerItem>& Item)
			{
				if (Item.IsValid() && Item->IsDirectory() && TreeView.IsValid())
				{
					if (HasMatchingDescendant(Item))
					{
						TreeView->SetItemExpansion(Item, true);
					}
					for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
					{
						ExpandAll(Child);
					}
				}
			};
			ExpandAll(Root);
		}
	}

	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SVerseExplorer::OnSearchTextCommitted(const FText& InText, ETextCommit::Type CommitType)
{
	if (CommitType == ETextCommit::OnEnter && !SearchText.IsEmpty())
	{
		// Find and select the first matching item
		for (const TSharedPtr<FVerseExplorerItem>& Root : RootItems)
		{
			TSharedPtr<FVerseExplorerItem> Match = FindFirstMatchingItem(Root);
			if (Match.IsValid() && TreeView.IsValid())
			{
				TreeView->SetSelection(Match);
				TreeView->RequestScrollIntoView(Match);
				break;
			}
		}
	}
}

ECheckBoxState SVerseExplorer::GetHideEmptyDirsCheckState() const
{
	return bHideEmptyDirs ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SVerseExplorer::OnHideEmptyDirsToggled(ECheckBoxState NewState)
{
	const bool bNewHideEmptyDirs = (NewState == ECheckBoxState::Checked);
	if (bNewHideEmptyDirs == bHideEmptyDirs)
	{
		return;
	}

	bHideEmptyDirs = bNewHideEmptyDirs;
	USolEditorUserSettings::SetHideEmptyDirsInVerseExplorer(bHideEmptyDirs);
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

bool SVerseExplorer::PassesFilter(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid())
	{
		return false;
	}

	if (bHideEmptyDirs && Item->IsDirectory() && !Item->bIsContentRoot && !Item->HasVerseFileDescendant())
	{
		return false;
	}

	// Search text filter
	if (!SearchText.IsEmpty())
	{
		const FString SearchStr = SearchText.ToString();
		// Show this item if it matches or has a matching descendant
		if (Item->DisplayName.Contains(SearchStr, ESearchCase::IgnoreCase))
		{
			return true;
		}
		return HasMatchingDescendant(Item);
	}

	return true;
}

bool SVerseExplorer::HasMatchingDescendant(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid())
	{
		return false;
	}

	const FString SearchStr = SearchText.ToString();
	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		if (Child->DisplayName.Contains(SearchStr, ESearchCase::IgnoreCase))
		{
			return true;
		}
		if (HasMatchingDescendant(Child))
		{
			return true;
		}
	}
	return false;
}

TSharedPtr<FVerseExplorerItem> SVerseExplorer::FindFirstMatchingItem(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid())
	{
		return nullptr;
	}

	const FString SearchStr = SearchText.ToString();

	if (Item->DisplayName.Contains(SearchStr, ESearchCase::IgnoreCase))
	{
		return Item;
	}

	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		TSharedPtr<FVerseExplorerItem> Result = FindFirstMatchingItem(Child);
		if (Result.IsValid())
		{
			return Result;
		}
	}

	return nullptr;
}

// ============================================================================
// Context Menu Actions
// ============================================================================

void SVerseExplorer::ContextMenu_CreateVerseFile(TSharedPtr<FVerseExplorerItem> ParentItem)
{
	if (!ParentItem.IsValid())
	{
		return;
	}

	FString DirPath = GetDiskPathForDirectory(ParentItem);
	FString NewFilePath;

	// Call the template delegate to get file content and name
	OnNewTemplateRequested.ExecuteIfBound(DirPath, NewFilePath);

	if (!NewFilePath.IsEmpty())
	{
		// Verify the file was actually created on disk
		if (!FPaths::FileExists(NewFilePath))
		{
			FMessageDialog::Open(EAppMsgType::Ok,
				FText::Format(LOCTEXT("CreateFileFailedBody", "Failed to create file at '{0}'."), FText::FromString(NewFilePath)),
				LOCTEXT("CreateFileFailedTitle", "Create File Failed"));
			return;
		}

		// Expand the parent folder so the new file is visible
		if (TreeView.IsValid())
		{
			TreeView->SetItemExpansion(ParentItem, true);
		}

		NotifyVerseFilesChanged({}, MakeArrayView(&NewFilePath, 1));
	}
}

void SVerseExplorer::ContextMenu_CreateModule(TSharedPtr<FVerseExplorerItem> ParentItem)
{
	if (!ParentItem.IsValid())
	{
		return;
	}

	FString DirPath = GetDiskPathForDirectory(ParentItem);
	FString ParentName = FPaths::GetCleanFilename(DirPath);

	// Find a unique module name: NewModule, NewModuleA, NewModuleB, ...
	FString ModuleName = TEXT("NewModule");
	FString ModuleDir = DirPath / ModuleName;
	bool bFoundValidName = false;

	if (ModuleName != ParentName && !IFileManager::Get().DirectoryExists(*ModuleDir))
	{
		bFoundValidName = true;
	}
	else
	{
		for (int32 i = 0; i < 26 && !bFoundValidName; ++i)
		{
			FString Suffix = FString::Chr(static_cast<TCHAR>(TEXT('A') + i));
			ModuleName = TEXT("NewModule") + Suffix;
			ModuleDir = DirPath / ModuleName;
			if (ModuleName != ParentName && !IFileManager::Get().DirectoryExists(*ModuleDir))
			{
				bFoundValidName = true;
			}
		}
	}

	if (!bFoundValidName)
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			FText::Format(LOCTEXT("CreateModuleFailedExistsBody", "'{0}' already exists. Please rename an existing module."), FText::FromString(ModuleName)),
			LOCTEXT("CreateModuleFailedExistsTitle", "Module Already Exists"));
		return;
	}

	if (!IFileManager::Get().MakeDirectory(*ModuleDir, /*Tree=*/true))
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			FText::Format(LOCTEXT("CreateModuleDirFailedBody", "Failed to create directory at '{0}'."), FText::FromString(ModuleDir)),
			LOCTEXT("CreateModuleDirFailedTitle", "Create Module Failed"));
		return;
	}

	// If ParentItem is ProjectRoot, resolve to the first content dir child for tree insertion
	TSharedPtr<FVerseExplorerItem> TreeParent = ParentItem;
	if (ParentItem->ItemType == EVerseExplorerItemType::ProjectRoot && ParentItem->Children.Num() > 0)
	{
		// Find the content dir child whose DiskPath matches where we created the module
		for (const TSharedPtr<FVerseExplorerItem>& Child : ParentItem->Children)
		{
			if (Child.IsValid() && ModuleDir.StartsWith(Child->DiskPath))
			{
				TreeParent = Child;
				break;
			}
		}
	}

	// Add the new directory item to the tree immediately for UI feedback
	TSharedPtr<FVerseExplorerItem> NewItem = MakeShared<FVerseExplorerItem>();
	NewItem->DisplayName = ModuleName;
	NewItem->DiskPath = ModuleDir;
	NewItem->ItemType = EVerseExplorerItemType::Directory;
	NewItem->Parent = TreeParent;

	// Build a package path for the new item
	FString ParentPackagePath = TreeParent->Path.ToString();
	NewItem->Path = FName(*(ParentPackagePath / ModuleName));

	TreeParent->Children.Add(NewItem);
	TreeParent->SortChildren();

	// Turn off hide-empty-dirs so the new (empty) module is visible
	bHideEmptyDirs = false;

	// Expand the parent and refresh the tree view
	if (TreeView.IsValid())
	{
		TreeView->SetItemExpansion(TreeParent, true);
		TreeView->RequestTreeRefresh();
	}

	OnInvalidateCachedPackages.ExecuteIfBound();
}

void SVerseExplorer::ContextMenu_RenameAndForward(TSharedPtr<FVerseExplorerItem> Item)
{
	ContextMenu_Rename(Item);
	// Only a rename that is being edited gets committed, which resets the flag. Otherwise it would last until the next rename.
	const TSharedPtr<SInlineEditableTextBlock>* TextBlock = Item.IsValid() ? InlineEditableTextBlocks.Find(Item->Path) : nullptr;
	bForwardRename = TextBlock && TextBlock->IsValid() && (*TextBlock)->IsInEditMode();
}

void SVerseExplorer::ContextMenu_Rename(TSharedPtr<FVerseExplorerItem> Item)
{
	bForwardRename = false;
	FText Reason;
	if (!CanRenameItem(Item, FString(), Reason))
	{
		return;
	}

	TSharedPtr<SInlineEditableTextBlock>* TextBlock = InlineEditableTextBlocks.Find(Item->Path);
	if (TextBlock && TextBlock->IsValid())
	{
		(*TextBlock)->SetReadOnly(false);
		FSlateApplication::Get().SetKeyboardFocus(TextBlock->ToSharedRef());
		(*TextBlock)->EnterEditingMode();
	}
}

void SVerseExplorer::OnRenameCommitted(const FText& NewText, ETextCommit::Type CommitType, TWeakPtr<FVerseExplorerItem> WeakItem)
{
	TSharedPtr<FVerseExplorerItem> PinnedItem = WeakItem.Pin();
	const bool bForward = std::exchange(bForwardRename, false);
	if (!PinnedItem.IsValid())
	{
		return;
	}

	// Always reset the text block to read-only, regardless of outcome
	if (TSharedPtr<SInlineEditableTextBlock>* TextBlock = InlineEditableTextBlocks.Find(PinnedItem->Path))
	{
		if (TextBlock->IsValid())
		{
			(*TextBlock)->SetReadOnly(true);
		}
	}

	if (CommitType == ETextCommit::OnCleared)
	{
		return;
	}

	const FString NewName = NewText.ToString().TrimStartAndEnd();
	// Unchanged, also when the extension was left out. Compared case-sensitively, so a case-only rename gets
	// CanRenameItem's reason rather than nothing.
	if (NewName.IsEmpty() || GetRenamedDiskPath(PinnedItem, NewName).Equals(PinnedItem->DiskPath, ESearchCase::CaseSensitive))
	{
		return;
	}

	// Before the forwarding is prepared, which takes analyzing the files, and before the warning.
	FText Reason;
	if (!CanRenameItem(PinnedItem, NewName, Reason))
	{
		FMessageDialog::Open(EAppMsgType::Ok, Reason, LOCTEXT("RenameFailedTitle", "Rename"));
		return;
	}

	if (bForward)
	{
		RequestItemMove(PinnedItem, GetRenamedDiskPath(PinnedItem, NewName));
	}
	else if (ConfirmVersePathBreakingChange())
	{
		ExecuteRename(PinnedItem, NewName);
	}
}

bool SVerseExplorer::ConfirmVersePathBreakingChange()
{
	// TODO: Remove this warning when it is no longer valid
	const FText WarningTitle = LOCTEXT("VersePathBreakingTitle", "Warning: Breaking Change");
	const FText WarningBody = LOCTEXT("VersePathBreakingBody",
		"When you move or rename a Verse file or module, references in Verse devices continue to use the old Verse path. "
		"This breaks their behavior until you replace the devices. Check the log for more info on Verse Paths.\n\n"
		"Saving your project while in this state may delete broken devices.\n\n"
		"Continue anyway?");
	return FMessageDialog::Open(EAppMsgType::YesNo, WarningBody, WarningTitle) == EAppReturnType::Yes;
}

bool SVerseExplorer::ExecuteRename(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName)
{
	if (!Item.IsValid() || NewName.IsEmpty())
	{
		return false;
	}

	return PerformItemMove(Item, GetRenamedDiskPath(Item, NewName));
}

FString SVerseExplorer::GetRenamedDiskPath(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName)
{
	const FStringView OldDiskPath = Item->DiskPath;
	FString NewDiskPath(FPathViews::GetPath(OldDiskPath));

	if (Item->IsFile())
	{
		// Preserve the original extension
		const FStringView Extension = FPathViews::GetExtension(OldDiskPath, /*bIncludeDot=*/true);
		FStringView BaseName = NewName;
		// Strip extension if user typed it
		if (BaseName.EndsWith(Extension))
		{
			BaseName.LeftChopInline(Extension.Len());
		}
		NewDiskPath /= BaseName;
		NewDiskPath += Extension;
	}
	else
	{
		NewDiskPath /= NewName;
	}

	return NewDiskPath;
}

bool SVerseExplorer::ExecuteMove(const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir)
{
	FText Reason;
	if (!CanMoveItemInto(Item, DestDir, Reason))
	{
		return false;
	}

	const FString NewDiskPath = DestDir->DiskPath / FPaths::GetCleanFilename(Item->DiskPath);
	return PerformItemMove(Item, NewDiskPath);
}

bool SVerseExplorer::ExecuteCopy(const TSharedPtr<FVerseExplorerItem>& Item, const TSharedPtr<FVerseExplorerItem>& DestDir)
{
	FText Reason;
	if (!CanMoveItemInto(Item, DestDir, Reason))
	{
		return false;
	}

	const FString OldDiskPath = Item->DiskPath;
	const FString NewDiskPath = DestDir->DiskPath / FPaths::GetCleanFilename(OldDiskPath);

	if (Item->IsFile())
	{
		if (IFileManager::Get().Copy(*NewDiskPath, *OldDiskPath) != COPY_OK)
		{
			return false;
		}
	}
	else if (!FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(*NewDiskPath, *OldDiskPath, /*bOverwriteAllExisting=*/false))
	{
		return false;
	}

	TArray<FString> OldFilePaths;
	CollectFilePaths(Item, OldFilePaths);

	TArray<FString> NewFilePaths;
	NewFilePaths.Reserve(OldFilePaths.Num());
	for (const FString& OldFilePath : OldFilePaths)
	{
		NewFilePaths.Add(NewDiskPath + OldFilePath.Mid(OldDiskPath.Len()));
	}

#if WITH_EDITOR
	if (ISourceControlModule::Get().IsEnabled() && NewFilePaths.Num() > 0)
	{
		ISourceControlModule::Get().GetProvider().Execute(ISourceControlOperation::Create<FMarkForAdd>(), NewFilePaths);
	}
#endif

	// Notify AR before the tree rebuild, which reads the new paths from it.
	NotifyVerseFilesChanged({}, NewFilePaths);

	RebuildTree();
	return true;
}

bool SVerseExplorer::RequestItemMove(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewDiskPath)
{
	if (!Item.IsValid())
	{
		return false;
	}

	using namespace VerseExplorerForwarding;

	const TSharedRef<FVerseExplorerItem> MovedItem = Item.ToSharedRef();
	TOptional<FMoveTree> Tree;
	EMoveChoice Choice = EMoveChoice::CompileNonIncremental;
	while (Choice == EMoveChoice::CompileNonIncremental)
	{
		TArray<FMoveIssue> Issues;
		if (bOfferForwardingDefinitions)
		{
			Tree = PrepareForwarding(MovedItem, NewDiskPath, Issues);
		}
		if (!Tree.IsSet())
		{
			Choice = ConfirmVersePathBreakingChange() ? EMoveChoice::Move : EMoveChoice::Cancel;
			break;
		}

		// Blocked files lose their contents, so only the files that get a forwarding file have forwardable definitions.
		const bool bHasForwardableDefinitions = Tree->AnyFile([](const FMoveTreeFile& File) { return File.HasForwardableDefinitions(); });
		Choice = ShowMoveDialog(*Tree, Issues, bHasForwardableDefinitions);
		if (Choice == EMoveChoice::CompileNonIncremental)
		{
			// Then the move is checked and asked about again, with the build information the files lacked.
			ISolarisLoadCompilerModule::FBuildParams BuildParams;
			BuildParams.BuildMode = ISolarisLoadCompilerModule::EBuildMode::All;
			ISolarisLoadCompilerModule::Get().RequestRebuild(BuildParams);
		}
	}

	bool bMoved = false;
	switch (Choice)
	{
	case EMoveChoice::Move:
		bMoved = PerformItemMove(Item, NewDiskPath);
		break;
	case EMoveChoice::MoveAndForward:
		bMoved = PerformItemMoveAndForward(*Tree);
		break;
	case EMoveChoice::Cancel:
	case EMoveChoice::CompileNonIncremental:
	default:
		return false;
	}

	if (!bMoved)
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			LOCTEXT("MoveFailed", "The files couldn't be moved. Something may already exist at the destination, or the files may be locked or not available from source control."),
			LOCTEXT("MoveDialogTitle", "Move Verse Files"));
	}
	return bMoved;
}

bool SVerseExplorer::PerformItemMoveAndForward(const VerseExplorerForwarding::FMoveTree& Tree)
{
	using namespace VerseExplorerForwarding;

	const FString NewDiskPath = Tree.NewFolderPath / Tree.NewName;
	if (FPaths::FileExists(NewDiskPath) || IFileManager::Get().DirectoryExists(*NewDiskPath))
	{
		return false;
	}

	// The folders, each before the folders in it, and the files.
	TArray<FString> OldFolderPaths;
	TArray<FString> NewFolderPaths;
	TArray<FString> OldFilePaths;
	TArray<FString> NewFilePaths;
	Tree.ForEachFolderAndFile([&OldFolderPaths, &NewFolderPaths, &OldFilePaths, &NewFilePaths](const IMoveTreeNode& Entry, const FStringView OldPath, const FStringView NewPath, bool)
	{
		if (Entry.AsDir())
		{
			OldFolderPaths.Emplace(OldPath);
			NewFolderPaths.Emplace(NewPath);
		}
		else
		{
			OldFilePaths.Emplace(OldPath);
			NewFilePaths.Emplace(NewPath);
		}
	});

#if WITH_EDITOR
	// Every old file is either replaced by a forwarding file, which keeps its history as an edit, or deleted. Checking
	// them all out first makes sure source control allows either before anything changes on disk.
	const bool bUseSourceControl = ISourceControlModule::Get().IsEnabled();
	if (bUseSourceControl && !USourceControlHelpers::CheckOutOrAddFiles(OldFilePaths, /*bSilent*/ true))
	{
		return false;
	}
#endif

	// Removes what the move created so far: the copied files, then the new folders, each after the folders in it.
	auto DeleteCopies = [&NewFolderPaths, &NewFilePaths]()
	{
		for (const FString& NewFilePath : NewFilePaths)
		{
			IFileManager::Get().Delete(*NewFilePath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}
		for (int32 Index = NewFolderPaths.Num() - 1; Index >= 0; --Index)
		{
			IFileManager::Get().DeleteDirectory(*NewFolderPaths[Index], /*RequireExists*/ false, /*Tree*/ false);
		}
	};
	// Like PerformItemMove, a folder move takes all its folders along, including those without files.
	for (const FString& NewFolderPath : NewFolderPaths)
	{
		if (!IFileManager::Get().MakeDirectory(*NewFolderPath, /*Tree*/ true))
		{
			DeleteCopies();
			return false;
		}
	}
	// Copy rather than move: the old files are overwritten with forwarding files afterwards.
	for (int32 Index = 0; Index < OldFilePaths.Num(); ++Index)
	{
		if (IFileManager::Get().Copy(*NewFilePaths[Index], *OldFilePaths[Index], /*Replace*/ false) != COPY_OK)
		{
			DeleteCopies();
			return false;
		}
	}

	TArray<FString> PathsToDelete;
	bool bForwardingFileFailed = false;
	Tree.ForEachFolderAndFile([&PathsToDelete, &bForwardingFileFailed](const IMoveTreeNode& Entry, const FStringView OldFilePath, const FStringView NewFilePath, bool)
	{
		const FMoveTreeFile* File = Entry.AsFile();
		if (!File)
		{
			return;
		}
		if (!File->HasForwardableDefinitions())
		{
			PathsToDelete.Emplace(OldFilePath);
			return;
		}

		const FString ForwardingSource = UE::Verse::GenerateForwardingFile(File->GetContents(), File->GetName(), UE::Verse::GetFolderScopeVersePath(FString(NewFilePath)));
		const FString ForwardingFilePath(OldFilePath);
		if (ForwardingSource.IsEmpty() || !FFileHelper::SaveStringToFile(ForwardingSource, *ForwardingFilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			// Without its forwarding file, the old file is deleted like in a plain move, so its definitions don't exist twice.
			UE_LOGF(LogVerseExplorer, Error, "Couldn't generate or write the forwarding file \"%ls\". The file is moved without forwarding definitions.", *ForwardingFilePath);
			PathsToDelete.Add(ForwardingFilePath);
			bForwardingFileFailed = true;
		}
	});

#if WITH_EDITOR
	// Reconcile with source control: add the files at their new paths and mark the old paths without a forwarding
	// file for delete, which also removes them from disk.
	if (bUseSourceControl)
	{
		ISourceControlModule::Get().GetProvider().Execute(ISourceControlOperation::Create<FMarkForAdd>(), NewFilePaths);
		if (!PathsToDelete.IsEmpty())
		{
			USourceControlHelpers::MarkFilesForDelete(PathsToDelete, /*bSilent*/ true);
		}
	}
	else
#endif
	{
		for (const FString& DeletedFilePath : PathsToDelete)
		{
			IFileManager::Get().Delete(*DeletedFilePath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}
	}

	// Remove the old folders that are empty now, those in a folder before it. Folders that hold forwarding files stay.
	for (int32 Index = OldFolderPaths.Num() - 1; Index >= 0; --Index)
	{
		// Tree = false to only delete empty folders.
		IFileManager::Get().DeleteDirectory(*OldFolderPaths[Index], /*RequireExists*/ false, /*Tree*/ false);
	}

	// Notify AR before the tree rebuild, which reads the new paths from it. The forwarding files stay at the old paths,
	// which the AR already knows.
	NotifyVerseFilesChanged(PathsToDelete, NewFilePaths);

	RebuildTree();

	if (bForwardingFileFailed)
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			LOCTEXT("ForwardingFilesFailed", "The files were moved, but some forwarding files couldn't be written. See the Output Log for details."),
			LOCTEXT("MoveDialogTitle", "Move Verse Files"));
	}
	return true;
}

bool SVerseExplorer::PerformItemMove(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewDiskPath)
{
	if (!Item.IsValid())
	{
		return false;
	}

	const FString OldDiskPath = Item->DiskPath;

	if (FPaths::FileExists(NewDiskPath) || IFileManager::Get().DirectoryExists(*NewDiskPath))
	{
		return false;
	}

	if (!IFileManager::Get().Move(*NewDiskPath, *OldDiskPath))
	{
		return false;
	}

	// Collect the (old -> new) path of every moved file. The AR and source control
	// both track individual files, not directories, so a directory move expands to
	// its file descendants. The tree still holds pre-move disk paths here.
	TArray<FString> OldFilePaths;
	CollectFilePaths(Item, OldFilePaths);

	TArray<FString> NewFilePaths;
	NewFilePaths.Reserve(OldFilePaths.Num());
	for (const FString& OldFilePath : OldFilePaths)
	{
		NewFilePaths.Add(NewDiskPath + OldFilePath.Mid(OldDiskPath.Len()));
	}

#if WITH_EDITOR
	// Reconcile with source control: add the files at their new paths and mark the
	// old paths for delete. This is a delete+add, not a history-preserving move.
	if (ISourceControlModule::Get().IsEnabled() && NewFilePaths.Num() > 0)
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		Provider.Execute(ISourceControlOperation::Create<FMarkForAdd>(), NewFilePaths);
		Provider.Execute(ISourceControlOperation::Create<FDelete>(), OldFilePaths);
	}
#endif

	// Notify AR before the tree rebuild, which reads the new paths from it.
	NotifyVerseFilesChanged(OldFilePaths, NewFilePaths);

	// Rebuild the entire tree from scratch rather than trying to patch
	// descendant paths in-place, which is fragile and error-prone.
	RebuildTree();
	return true;
}

void SVerseExplorer::CollectFilePaths(const TSharedPtr<FVerseExplorerItem>& Item, TArray<FString>& OutFilePaths)
{
	if (!Item.IsValid())
	{
		return;
	}

	if (Item->IsFile())
	{
		OutFilePaths.Add(Item->DiskPath);
	}

	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		CollectFilePaths(Child, OutFilePaths);
	}
}

void SVerseExplorer::NotifyVerseFilesChanged(TConstArrayView<FString> RemovedFilePaths, TConstArrayView<FString> AddedFilePaths)
{
	// VerseDeleted/VerseCreated update the AR synchronously and return false for files the AR doesn't
	// track (non-Verse files or paths outside a mounted content root), so OnVerseFilesChanged
	// listeners already see these changes.
	bool bAnyVerseFileChanged = false;
	if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
	{
		for (const FString& RemovedFilePath : RemovedFilePaths)
		{
			if (AssetRegistry->VerseDeleted(RemovedFilePath))
			{
				bAnyVerseFileChanged = true;
			}
			else
			{
				UE_LOGF(LogVerseExplorer, Verbose, "Asset Registry did not unregister '%ls' (not a Verse file or not under a mounted content root)", *RemovedFilePath);
			}
		}
		for (const FString& AddedFilePath : AddedFilePaths)
		{
			if (AssetRegistry->VerseCreated(AddedFilePath))
			{
				bAnyVerseFileChanged = true;
			}
			else
			{
				UE_LOGF(LogVerseExplorer, Verbose, "Asset Registry did not register '%ls' (not a Verse file or not under a mounted content root)", *AddedFilePath);
			}
		}
	}

	OnInvalidateCachedPackages.ExecuteIfBound();

	if (bAnyVerseFileChanged)
	{
		OnVerseFilesChanged.ExecuteIfBound();
	}
}

TSharedPtr<FVerseExplorerItem> SVerseExplorer::ResolveDropTargetDir(const TSharedPtr<FVerseExplorerItem>& Target) const
{
	if (!Target.IsValid())
	{
		return nullptr;
	}
	if (Target->IsDirectory())
	{
		return Target;
	}
	return Target->Parent.Pin();
}

bool SVerseExplorer::CanRenameItem(const TSharedPtr<FVerseExplorerItem>& Item, const FString& NewName, FText& OutReason) const
{
	if (!Item.IsValid())
	{
		OutReason = LOCTEXT("RenameInvalidItem", "Invalid item.");
		return false;
	}

	// Like for moves, roots (project/content-dir) and read-only items can't be renamed.
	if (Item->bIsContentRoot || Item->ItemType == EVerseExplorerItemType::ProjectRoot || Item->bIsReadOnly)
	{
		OutReason = LOCTEXT("RenameNotRenamable", "This item can't be renamed.");
		return false;
	}

	if (NewName.IsEmpty())
	{
		return true;
	}

	// A rename keeps the item in its folder; moving it takes a move.
	if (NewName.Contains(TEXT("/")) || NewName.Contains(TEXT("\\")) || NewName == TEXT(".") || NewName == TEXT(".."))
	{
		OutReason = LOCTEXT("RenameNotAName", "A name can't contain path separators or be \".\" or \"..\".");
		return false;
	}
	if (!FPaths::ValidatePath(NewName, &OutReason))
	{
		return false;
	}

	// The names the compiler accepts, see CSourceFileProject: a folder is a module, and a Verse file a snippet.
	const FString NewDiskPath = GetRenamedDiskPath(Item, NewName);
	const FString NewFileName = FPaths::GetCleanFilename(NewDiskPath);
	const uLang::CUTF8String NewFileNameULang = FULangConversionUtils::FStringToULangStr(NewFileName);
	if (!Item->IsFile())
	{
		if (!uLang::CSourceFileProject::IsValidModuleName(NewFileNameULang.ToStringView()))
		{
			OutReason = FText::Format(LOCTEXT("RenameInvalidModuleName", "'{0}' isn't a valid module name. It has to start with a letter or an underscore and may only contain letters, digits and underscores."),
				FText::FromString(NewFileName));
			return false;
		}
	}
	else if (NewFileName.EndsWith(TEXT(".verse")))
	{
		if (!uLang::CSourceFileProject::IsValidSnippetFileName(NewFileNameULang.ToStringView()))
		{
			OutReason = FText::Format(LOCTEXT("RenameInvalidVerseFileName", "'{0}' isn't a valid Verse file name."), FText::FromString(NewFileName));
			return false;
		}
	}

	// PerformItemMove refuses any existing destination, which on a case-insensitive file system includes the item itself.
	if (FPaths::IsSamePath(NewDiskPath, Item->DiskPath))
	{
		OutReason = LOCTEXT("RenameCaseOnly", "A rename can't only change the letter case of a name.");
		return false;
	}
	if (FPaths::FileExists(NewDiskPath) || IFileManager::Get().DirectoryExists(*NewDiskPath))
	{
		OutReason = FText::Format(LOCTEXT("RenameNameCollision", "'{0}' already exists in this folder."), FText::FromString(NewFileName));
		return false;
	}
	return true;
}

bool SVerseExplorer::CanMoveItemInto(const TSharedPtr<FVerseExplorerItem>& Source, const TSharedPtr<FVerseExplorerItem>& DestDir, FText& OutReason) const
{
	if (!Source.IsValid() || !DestDir.IsValid())
	{
		OutReason = LOCTEXT("MoveInvalidItem", "Invalid item.");
		return false;
	}

	// Roots (project/content-dir) and read-only items can't be moved.
	if (Source->bIsContentRoot || Source->ItemType == EVerseExplorerItemType::ProjectRoot || Source->bIsReadOnly)
	{
		OutReason = LOCTEXT("MoveSourceNotMovable", "This item can't be moved.");
		return false;
	}

	if (!DestDir->IsDirectory() || DestDir->bIsReadOnly)
	{
		OutReason = LOCTEXT("MoveDestNotWritable", "Can't move into this location.");
		return false;
	}

	if (Source == DestDir)
	{
		OutReason = LOCTEXT("MoveIntoSelf", "Can't move an item into itself.");
		return false;
	}

	// Moving a folder into itself or one of its own descendants is invalid.
	if (DestDir->DiskPath == Source->DiskPath || FPaths::IsUnderDirectory(DestDir->DiskPath, Source->DiskPath))
	{
		OutReason = LOCTEXT("MoveIntoDescendant", "Can't move a folder into itself or one of its subfolders.");
		return false;
	}

	// No-op: already directly inside the destination.
	if (TSharedPtr<FVerseExplorerItem> CurrentParent = Source->Parent.Pin(); CurrentParent == DestDir)
	{
		OutReason = LOCTEXT("MoveAlreadyHere", "Already in this folder.");
		return false;
	}

	const FString NewDiskPath = DestDir->DiskPath / FPaths::GetCleanFilename(Source->DiskPath);
	if (FPaths::FileExists(NewDiskPath) || IFileManager::Get().DirectoryExists(*NewDiskPath))
	{
		OutReason = FText::Format(LOCTEXT("MoveNameCollision", "'{0}' already exists in the destination."),
			FText::FromString(FPaths::GetCleanFilename(Source->DiskPath)));
		return false;
	}

	return true;
}

void SVerseExplorer::ContextMenu_Delete(TSharedPtr<FVerseExplorerItem> Item)
{
	if (!Item.IsValid() || Item->bIsReadOnly)
	{
		return;
	}

	const FText ConfirmTitle = LOCTEXT("ConfirmDeleteTitle", "Confirm Delete");
	const FText ConfirmText = FText::Format(
		LOCTEXT("ConfirmDeleteBody", "Are you sure you want to delete '{0}'?"),
		FText::FromString(Item->DisplayName));

	if (FMessageDialog::Open(EAppMsgType::YesNo, ConfirmText, ConfirmTitle) != EAppReturnType::Yes)
	{
		return;
	}

	ExecuteDelete(Item);
}

bool SVerseExplorer::ExecuteDelete(const TSharedPtr<FVerseExplorerItem>& Item)
{
	if (!Item.IsValid())
	{
		return false;
	}

	// Delete from disk first, before SCC marks the file — P4's FDelete
	// removes the working copy, which would cause IFileManager::Delete
	// to fail if we ran SCC first.
	if (Item->IsFile())
	{
		if (!IFileManager::Get().Delete(*Item->DiskPath))
		{
			return false;
		}
	}
	else
	{
		if (!IFileManager::Get().DeleteDirectory(*Item->DiskPath, /*RequireExists=*/false, /*Tree=*/true))
		{
			return false;
		}
	}

#if WITH_EDITOR
	// Mark for SCC delete after disk deletion succeeded. SCC tracks individual files,
	// so a directory delete expands to its file descendants.
	if (ISourceControlModule::Get().IsEnabled())
	{
		TArray<FString> DeletedFilePaths;
		CollectFilePaths(Item, DeletedFilePaths);
		if (DeletedFilePaths.Num() > 0)
		{
			ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
			Provider.Execute(ISourceControlOperation::Create<FDelete>(), DeletedFilePaths);
		}
	}
#endif

	NotifyItemRemoved(Item);
	return true;
}

void SVerseExplorer::NotifyItemRemoved(const TSharedPtr<FVerseExplorerItem>& Item)
{
	// Remove from parent's children
	TSharedPtr<FVerseExplorerItem> ParentItem = Item->Parent.Pin();
	if (ParentItem.IsValid())
	{
		ParentItem->Children.Remove(Item);
	}
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}

	// Notify AR immediately so the cache updates without waiting for the
	// directory watcher tick. If the file reappears later (e.g., P4 revert),
	// the watcher will re-discover it and fire OnVerseAdded.
	TArray<FString> RemovedFilePaths;
	CollectFilePaths(Item, RemovedFilePaths);
	NotifyVerseFilesChanged(RemovedFilePaths, {});
}

void SVerseExplorer::ContextMenu_OpenInFileExplorer(TSharedPtr<FVerseExplorerItem> Item)
{
	if (Item.IsValid())
	{
		if (Item->IsFile())
		{
			FPlatformProcess::ExploreFolder(*FPaths::GetPath(Item->DiskPath));
		}
		else
		{
			FPlatformProcess::ExploreFolder(*Item->DiskPath);
		}
	}
}

void SVerseExplorer::ContextMenu_OpenWithDefaultEditor(TSharedPtr<FVerseExplorerItem> Item)
{
	if (Item.IsValid() && Item->IsFile())
	{
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*Item->DiskPath);
	}
}

void SVerseExplorer::ContextMenu_CopyPath(TSharedPtr<FVerseExplorerItem> Item)
{
	if (Item.IsValid())
	{
		FPlatformApplicationMisc::ClipboardCopy(*Item->DiskPath);
	}
}

void SVerseExplorer::ContextMenu_ExpandAll(TSharedPtr<FVerseExplorerItem> Item)
{
	SetExpansionRecursive(Item, true);
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SVerseExplorer::ContextMenu_CollapseAll(TSharedPtr<FVerseExplorerItem> Item)
{
	SetExpansionRecursive(Item, false);
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SVerseExplorer::SetExpansionRecursive(const TSharedPtr<FVerseExplorerItem>& Item, bool bExpanded)
{
	if (!Item.IsValid() || !TreeView.IsValid())
	{
		return;
	}

	if (Item->IsDirectory())
	{
		TreeView->SetItemExpansion(Item, bExpanded);
	}

	for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
	{
		SetExpansionRecursive(Child, bExpanded);
	}
}

// ============================================================================
// SCC Context Menu Actions
// ============================================================================

void SVerseExplorer::ExecuteSCCOperation(const TSharedPtr<FVerseExplorerItem>& Item, const FSourceControlOperationRef& InOperation)
{
#if WITH_EDITOR
	if (Item.IsValid() && ISourceControlModule::Get().IsEnabled())
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		Provider.Execute(InOperation, Item->DiskPath);
		
		// Refresh the cached SCC state so the icon updates immediately
		Provider.Execute(ISourceControlOperation::Create<FUpdateStatus>(), Item->DiskPath);
	}
#endif
}

void SVerseExplorer::ContextMenu_SCCCheckout(TSharedPtr<FVerseExplorerItem> Item)
{
	ExecuteSCCOperation(Item, ISourceControlOperation::Create<FCheckOut>());
}

void SVerseExplorer::ContextMenu_SCCAdd(TSharedPtr<FVerseExplorerItem> Item)
{
	ExecuteSCCOperation(Item, ISourceControlOperation::Create<FMarkForAdd>());
}

void SVerseExplorer::ContextMenu_SCCDelete(TSharedPtr<FVerseExplorerItem> Item)
{
#if WITH_EDITOR
	// Only mark for SCC deletion — do not delete from disk.
	// The regular "Delete" context menu entry handles disk deletion with a confirmation dialog.
	ExecuteSCCOperation(Item, ISourceControlOperation::Create<FDelete>());
#endif
}

void SVerseExplorer::ContextMenu_SCCRevert(TSharedPtr<FVerseExplorerItem> Item)
{
	ExecuteSCCOperation(Item, ISourceControlOperation::Create<FRevert>());
}

void SVerseExplorer::ContextMenu_SCCDiff(TSharedPtr<FVerseExplorerItem> Item)
{
#if WITH_EDITOR
	if (!Item.IsValid() || !Item->IsFile())
	{
		return;
	}

	if (!ISourceControlModule::Get().IsEnabled())
	{
		return;
	}

	ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();

	// Fetch revision history for this file
	TSharedRef<FUpdateStatus> UpdateStatusOp = ISourceControlOperation::Create<FUpdateStatus>();
	UpdateStatusOp->SetUpdateHistory(true);
	if (Provider.Execute(UpdateStatusOp, Item->DiskPath) != ECommandResult::Succeeded)
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			LOCTEXT("DiffUpdateStatusFailed", "Failed to retrieve revision history from source control."),
			LOCTEXT("DiffFailedTitle", "Diff Failed"));
		return;
	}

	FSourceControlStatePtr FileState = Provider.GetState(Item->DiskPath, EStateCacheUsage::Use);
	if (!FileState.IsValid() || FileState->GetHistorySize() == 0)
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			LOCTEXT("DiffNoHistory", "No revision history available for this file."),
			LOCTEXT("DiffFailedTitle", "Diff Failed"));
		return;
	}

	// Get the head depot revision
	TSharedPtr<ISourceControlRevision, ESPMode::ThreadSafe> DepotRevision = FileState->GetHistoryItem(0);
	if (!DepotRevision.IsValid())
	{
		return;
	}

	// Download depot version to a temp file
	FString DepotFilePath;
	if (!DepotRevision->Get(DepotFilePath))
	{
		FMessageDialog::Open(EAppMsgType::Ok,
			LOCTEXT("DiffDownloadFailed", "Failed to download the depot version of this file."),
			LOCTEXT("DiffFailedTitle", "Diff Failed"));
		return;
	}

	// Launch VS Code diff: depot version (left) vs local version (right)
	const FString VSCodePath = ISolarisEditorModule::Get().GetVSCodeExecutablePath();
	if (VSCodePath.IsEmpty())
	{
		// Fall back to opening both files with the system default
		FPlatformProcess::LaunchFileInDefaultExternalApplication(*DepotFilePath);
		return;
	}

	FString LocalPath = Item->DiskPath;
	FPaths::MakePlatformFilename(LocalPath);

	const FString Arguments = FString::Printf(TEXT("--disable-workspace-trust --diff \"%s\" \"%s\""), *DepotFilePath, *LocalPath);
	FProcHandle ProcHandle = FPlatformProcess::CreateProc(*VSCodePath, *Arguments, true, true, true, nullptr, 0, nullptr, nullptr, nullptr);
	if (ProcHandle.IsValid())
	{
		FPlatformProcess::CloseProc(ProcHandle);
	}
#endif
}

void SVerseExplorer::ContextMenu_SCCRefresh(TSharedPtr<FVerseExplorerItem> Item)
{
	ExecuteSCCOperation(Item, ISourceControlOperation::Create<FUpdateStatus>());
}

// ============================================================================
// Asset Registry Event Handlers
// ============================================================================

void SVerseExplorer::OnVerseFileAdded(FName FilePath)
{
	bRebuildRequested = true;

	// Defer the rebuild to the next frame to coalesce multiple events.
	if (!RebuildTimerHandle.IsValid())
	{
		RebuildTimerHandle = RegisterActiveTimer(0.0f,
			FWidgetActiveTimerDelegate::CreateLambda(
				[this](double /*InCurrentTime*/, float /*InDeltaTime*/) -> EActiveTimerReturnType
				{
					RebuildTimerHandle.Reset();
					if (bRebuildRequested)
					{
						bRebuildRequested = false;
						RebuildTree();
					}
					return EActiveTimerReturnType::Stop;
				}));
	}
}

void SVerseExplorer::OnVerseFileRemoved(FName FilePath)
{
	OnVerseFileAdded(FilePath);
}

// ============================================================================
// Source Control Event Handlers
// ============================================================================

void SVerseExplorer::OnSourceControlStateChanged()
{
	// Refresh the tree view so SCC icons update. The AR directory watcher
	// handles file additions/removals from external SCC operations (e.g.,
	// reverting a P4 delete) and fires OnVerseAdded/OnVerseRemoved which
	// triggers a full RebuildTree separately.
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

void SVerseExplorer::OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider)
{
	// Unregister from old provider
	if (SourceControlStateChangedHandle.IsValid())
	{
		OldProvider.UnregisterSourceControlStateChanged_Handle(SourceControlStateChangedHandle);
	}

	// Register with new provider
	SourceControlStateChangedHandle = NewProvider.RegisterSourceControlStateChanged_Handle(
		FSourceControlStateChanged::FDelegate::CreateSP(this, &SVerseExplorer::OnSourceControlStateChanged));

	// Refresh tree to update SCC icons
	if (TreeView.IsValid())
	{
		TreeView->RequestTreeRefresh();
	}
}

// ============================================================================
// Icon Helpers
// ============================================================================

const FSlateBrush* SVerseExplorer::GetIconForItem(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid())
	{
		return nullptr;
	}

	// Use ProtoLem Verse-themed icons when available, fall back to FAppStyle
	const ISlateStyle* ProtoLemStyle = FSlateStyleRegistry::FindSlateStyle("ProtoLem");

	switch (Item->ItemType)
	{
	case EVerseExplorerItemType::ProjectRoot:
		return ProtoLemStyle ? ProtoLemStyle->GetBrush("pkg_icon") : FAppStyle::GetBrush("Icons.Settings");

	case EVerseExplorerItemType::Directory:
	case EVerseExplorerItemType::ContentDirectory:
		return ProtoLemStyle ? ProtoLemStyle->GetBrush("ClosedFolderIcon") : FAppStyle::GetBrush("ContentBrowser.AssetTreeFolderClosed");

	case EVerseExplorerItemType::VerseFile:
		return ProtoLemStyle ? ProtoLemStyle->GetBrush("enum_icon") : FAppStyle::GetBrush("Icons.File");

	case EVerseExplorerItemType::ModuleFile:
		return ProtoLemStyle ? ProtoLemStyle->GetBrush("module_icon") : FAppStyle::GetBrush("Icons.Settings");

	default:
		return ProtoLemStyle ? ProtoLemStyle->GetBrush("enum_icon") : FAppStyle::GetBrush("Icons.File");
	}
}

const FSlateBrush* SVerseExplorer::GetSCCIconForItem(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid() || !Item->IsFile())
	{
		return nullptr;
	}

#if WITH_EDITOR
	if (ISourceControlModule::Get().IsEnabled())
	{
		ISourceControlProvider& Provider = ISourceControlModule::Get().GetProvider();
		TSharedPtr<ISourceControlState, ESPMode::ThreadSafe> State = Provider.GetState(Item->DiskPath, EStateCacheUsage::Use);
		if (State.IsValid() && (State->IsSourceControlled() || State->IsAdded()))
		{
			return State->GetIcon().GetSmallIcon();
		}
	}
#endif

	return nullptr;
}

// ============================================================================
// Expansion State
// ============================================================================

void SVerseExplorer::PersistExpansionStateToSettings()
{
	// Persist only the newest MaxPersistedExpandedPaths entries so the saved list
	// stays bounded across sessions; older expansions are dropped.
	const int32 FirstIndex = FMath::Max(0, ExpandedPaths.Num() - MaxPersistedExpandedPaths);

	TArray<FString> PathStrings;
	PathStrings.Reserve(ExpandedPaths.Num() - FirstIndex);
	for (int32 Index = FirstIndex; Index < ExpandedPaths.Num(); ++Index)
	{
		PathStrings.Add(ExpandedPaths[Index].ToString());
	}
	USolEditorUserSettings::SetVerseExplorerExpandedPaths(PathStrings);
	bHasSavedExpansionState = true;
}

void SVerseExplorer::RestoreExpansionState()
{
	if (!TreeView.IsValid() || ExpandedPaths.Num() == 0)
	{
		return;
	}

	// Walk the tree and re-expand items that were previously expanded
	TFunction<void(const TSharedPtr<FVerseExplorerItem>&)> RestoreExpansion;
	RestoreExpansion = [this, &RestoreExpansion](const TSharedPtr<FVerseExplorerItem>& Item)
	{
		if (!Item.IsValid())
		{
			return;
		}

		if (ExpandedPaths.Contains(Item->Path))
		{
			TreeView->SetItemExpansion(Item, true);
		}

		for (const TSharedPtr<FVerseExplorerItem>& Child : Item->Children)
		{
			RestoreExpansion(Child);
		}
	};

	for (const TSharedPtr<FVerseExplorerItem>& Root : RootItems)
	{
		RestoreExpansion(Root);
	}
}

// ============================================================================
// Helpers
// ============================================================================

FString SVerseExplorer::GetDiskPathForDirectory(const TSharedPtr<FVerseExplorerItem>& Item) const
{
	if (!Item.IsValid())
	{
		return FString();
	}

	// ProjectRoot is a virtual node — use the first content dir
	if (Item->ItemType == EVerseExplorerItemType::ProjectRoot)
	{
		return ContentDirs.Num() > 0 ? ContentDirs[0] : FString();
	}

	if (Item->IsDirectory())
	{
		return Item->DiskPath;
	}

	// For files, return the parent directory
	TSharedPtr<FVerseExplorerItem> ParentItem = Item->Parent.Pin();
	if (ParentItem.IsValid())
	{
		return ParentItem->DiskPath;
	}

	return FPaths::GetPath(Item->DiskPath);
}

bool SVerseExplorer::IsPathInContentDirs(const FString& Path) const
{
	for (const FString& ContentDir : ContentDirs)
	{
		if (Path == ContentDir || FPaths::IsUnderDirectory(Path, ContentDir))
		{
			return true;
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
