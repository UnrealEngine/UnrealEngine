// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SCodeOutlinerWidget.h"
#include "UnrealFileSystem.h"
#include "HAL/FileManager.h"
#include "VplModel.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Images/SImage.h"
#include "Framework/Views/TableViewTypeTraits.h"
#include "Framework/MetaData/DriverMetaData.h"
#include "Framework/Application/SlateApplication.h"
#include "VplSharedTypes.h" // for TSRefMapKeyFuncs
#include "VplStyle.h"
#include "TSRefTypeTraits.h"
#include "VersaTilesIde.h"
#include "SVstTreeWidget.h"
#include "ULangUEUtils.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Syntax/VstNode.h" // for Vst::Node, GeneratePathToNode()
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/SourceProject/SourceProjectUtils.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "UnrealFileSystem.h"

#include "Misc/MessageDialog.h"

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
#include "ISourceControlModule.h"
#include "ISourceControlState.h"
#include "ISourceControlProvider.h"
#endif

#define LOCTEXT_NAMESPACE "ProtoLem"

// TODO: (stanley.hayes): This should not be globally scoped 
using FVstTreeItemType = Verse::Vst::TNodeRef<Verse::Vst::Node>;

enum class EDirectoryViewItemType : uint8
{
	Unknown = 1 << 0,
	ModuleFile = 1 << 1,
	VerseFile = 1 << 2,
	ProjectFile = 1 << 3,
	Directory = 1 << 4,
	ModuleDirectory = 1 << 5,
	PackageFile = 1 << 6,
	File = 1 << 7,
};
ENUM_CLASS_FLAGS(EDirectoryViewItemType);

enum class EViewFilters : uint32_t
{
	None = 0,
	HideEmptyDirectories = 1,
	// Future combinations of filters can be applied here.
};
ENUM_CLASS_FLAGS(EViewFilters);

struct FDirectoryViewItem 
{
	FDirectoryViewItem(TSharedPtr<FDirectoryViewItem>InParent): Parent(InParent) {}

	::TArray<TSharedRef<FDirectoryViewItem>> Children;
	uLang::CUTF8String Path = "";
	uLang::CUTF8String VersePath = "";
	Verse::Vst::TNodePtr<Verse::Vst::Node> VstNodePtr = nullptr;
	TSharedPtr<FDirectoryViewItem> Parent = nullptr;
	EDirectoryViewItemType ItemType = EDirectoryViewItemType::Unknown;
	bool bIsReadOnly = false;
	bool bExpand = true;
};

DEFINE_LOG_CATEGORY_STATIC(LogCodeOutlinerWidget, Log, All);

/* SCodeOutlinerWidget
 ******************************************************************************/

class SCodeOutlinerWidget final : public SCompoundWidget, public ICodeOutliner
{
public:
	TSharedRef<SWidget> MakeWidgetForNode(const FVstTreeItemType& InNode, const TArray<FString>& CheckedOutFiles);
	TSharedRef<SWidget> MakeWidgetForDirectoryItem(const TSharedPtr<FDirectoryViewItem>& InNode, const TArray<FString>& CheckedOutFiles);
	SCodeOutlinerWidget();
	~SCodeOutlinerWidget();

	SLATE_BEGIN_ARGS(SCodeOutlinerWidget)
		: _InView(ECodeOutlinerViewType::FilesAndDirectoriesOnly)
	{}
	SLATE_ARGUMENT(ECodeOutlinerViewType, InView)
	SLATE_END_ARGS()

	// TODO: stanley.hayes Move all these arguments into a SCodeOutlinerWidgetConfig Struct
	void Construct(const FArguments& Args, const TSharedPtr<Verse::CVplModel>& InVplModel, const Verse::Vst::TNodePtr<Verse::Vst::Project>& ProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected InOnDirTreeItemSelected, FOnVstNodeRequested InOnVstNodeRequested);

	//~ Begin ICodeOutliner interface
	virtual TSharedRef<SWidget> AsWidget() override { return SharedThis(this); }
	virtual void RefreshCodeOutlinerModel(const TSharedRef<Verse::CVplModel>& InModel) override;
	virtual void UpdateProject(const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProject) override;
	virtual void UpdateProjectContentDirs(TArray<uLang::CUTF8String> InProjectContentDirs) override;
	virtual void RefreshDirectoryTreeSource(const uLang::CUTF8StringView& ProjectPath) override;
	virtual void DirectSelect(Verse::Vst::TNodeRef<Verse::Vst::Node> InNode) override;
	virtual TArray<uLang::CUTF8StringView> GetSelectedItemPaths() const override;
	virtual void RebuildTree() override;
	//~ End ICodeOutliner interface

	FText CheckQuery() { return Query; };

	/// Executed when the end-user requests a rename operation from the context menu, the list item becomes editable, and the user either hits enter or clicks oursite the editable textbox
	void OnSelectionTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo);

	TSharedPtr<FVersaTileSourceControlHelpers> GetSourceControlHelper() { return SourceControlHelper; };

private:
	void ModelViewSetup();
	void OnVstStructureChange(const Verse::CStructureChangedEvent& e, bool);
	void OnDataSourceChanged();
	void OnTreeSelectionChanged(const TSharedPtr<FDirectoryViewItem> InItem, const ESelectInfo::Type SelectionType);
	void OnVstTreeSelectionChangedDoubleClick(const FVstTreeItemType InItem);
	void OnDirTreeSelectionChangedDoubleClick(const TSharedPtr<FDirectoryViewItem> InItem);
	void RenameEntryCallback(const TSharedPtr<FDirectoryViewItem> InItem);
	void UpdateProjectName(const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProjectVst);
	void RefreshCodeOutlinerModel(const Verse::Vst::NodeArray& NewTreeSource);
	bool PopulateChildrenForDirectoryTreeItem(const TSharedRef<FDirectoryViewItem> Item);

	// Throws a modal warning to the user if the parameters match when ignoring case 
	bool CheckForCaseOnlyRename(const uLang::CUTF8StringView& PathA, const uLang::CUTF8StringView& PathB) const;

	TSharedPtr<SWidget> OnVstTreeContextMenuOpening();
	TSharedPtr<SWidget> OnDirTreeContextMenuOpening();
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	
	// functions for 'hide empty verse directories' checkbox
	ECheckBoxState FilterCheckBoxState() const;
	// This callback is invoked whenever the user toggles the state of the `Hide empty Verse directories` button in the UI.
	void OnFilterCheckboxStateChange(const ECheckBoxState NewState);

	TMap<uLang::CUTF8String, TSharedPtr<SInlineEditableTextBlock>> EditableTextBoxes;

#if WITH_EDITOR
	void OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider);
#endif
	void OnSourceControlStateChanged();

	uLang::CUTF8String ProjectName;
	TArray<uLang::CUTF8String> ProjectContentDirs;
	FText Query;

	TArray<FVstTreeItemType> TreeItemsSource;
	TArray<TSharedPtr<FDirectoryViewItem>> SourceDirectories;
	TSet<TSharedRef<FDirectoryViewItem>> ItemsWithDescendantContainingQuery;
	TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>> NodesWithDescendantContainingQuery;

	TSharedPtr<Verse::CVplModel> VplModel;
	TSharedPtr<STreeView<FVstTreeItemType>> VstTreeViewWidget;
	TSharedPtr<STreeView<TSharedPtr<FDirectoryViewItem>>> DirectoryTreeViewWidget;
	TSharedPtr<SHorizontalBox> HeaderBox;
	TSharedPtr<SHorizontalBox> QuickAccessToolbar;
	TSharedPtr<STextBlock> HeaderText;
	TSharedPtr<FVersaTileSourceControlHelpers> SourceControlHelper;

	uLang::TSPtr<uLang::CSourceFileProject> SourceProject; 
	Verse::Vst::TNodePtr<Verse::Vst::Project> ProjectVst;
	Verse::Vst::TNodePtr<Verse::Vst::Node> CurrentSelection; 
	TSharedPtr<FDirectoryViewItem> SelectedItem;
	
	FDelegateHandle SourceControlStateChangedDelegateHandle;
	FOnVerseExplorerSelected OnDirItemSelected;
	FOnCodeOutlinerSelected OnVstItemSelected;
	FOnVstNodeRequested OnVstNodeRequested;

	TSet<uLang::CUTF8String> DirectoriesWithVerse;
	ECodeOutlinerViewType CodeOutlinerViewType;
	EViewFilters ViewFilters;

	bool bShouldRefresh;

	static constexpr float ItemPadding = 3.0f;
	static constexpr int32 DefaultExpansionDepth = 2;
};

SCodeOutlinerWidget::SCodeOutlinerWidget()
	: VstTreeViewWidget(nullptr)
	, DirectoryTreeViewWidget(nullptr)
	, HeaderBox(nullptr)
	, HeaderText(nullptr)
	, SourceProject(nullptr)
	, CurrentSelection(nullptr)
	, SelectedItem(nullptr)
	, ViewFilters(EViewFilters::HideEmptyDirectories)
{
	DirectoriesWithVerse.Reserve(64);
}

TSharedRef<SWidget> SCodeOutlinerWidget::MakeWidgetForDirectoryItem(const TSharedPtr<FDirectoryViewItem>& InNode, const TArray<FString>& CheckedOutFiles)
{
	if (!InNode.IsValid())
	{
		UE_LOGF(LogCodeOutlinerWidget, Error, "Attempting to make List View Widget for invalid item");
		return SNew(SImage).Image(VplStyle().OptionalSymbol);
	}

	uLang::CUTF8String Name; 
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	if (FileSystem->DoesFileExist(InNode->Path.AsCString()))
	{
		uLang::CUTF8StringView Directory;
		uLang::CUTF8StringView File;
		uLang::FilePathUtils::SplitPath(InNode->Path, Directory, File);

		if (InNode->ItemType == EDirectoryViewItemType::ProjectFile)
		{
			uLang::CUTF8StringView InFileName;
			uLang::CUTF8StringView InFileExtension;
			uLang::FilePathUtils::SplitFileName(File, InFileName, InFileExtension);
			Name = InFileName;
		}
		else
		{
			Name = File;
		}
	}
	else if (FileSystem->DoesDirectoryExist(InNode->Path.AsCString()))
	{
		if (InNode->ItemType == EDirectoryViewItemType::ModuleDirectory)
		{
			// Display top-level module 'content' folders via their VersePath to disambiguate multiple modules in the same project
			
			uLang::CUTF8StringBuilder DisplayName(InNode->VersePath);
			// We distinguish between the source code versus the implicitly-created `Assets` package for asset reflection,
			// since they would otherwise have the same Verse path in Verse Explorer and potentially confuse creators.
			static constexpr char AssetsPackageSuffix[] = "-Assets";
			if (InNode->Path.IsFilled() &&
				ULANG_ENSUREF(InNode->Path != AssetsPackageSuffix,
					"A Verse package should not be able to be given the name of `/Assets`! This indicates an issue "
					"with the way the package was created! (Verse path: %s)",
					InNode->VersePath.AsCString()) &&
				InNode->Path.ToStringView().EndsWith(AssetsPackageSuffix))
			{
				DisplayName.Append(" (Assets)");
			}

			Name = DisplayName.MoveToString();
		}
		else
		{
			Name = uLang::FilePathUtils::GetNameFromFileOrDir(InNode->Path);
		}
	}

	TSharedPtr<SInlineEditableTextBlock> EditableTextBox = SNew(SInlineEditableTextBlock)
		.OnTextCommitted(this, &SCodeOutlinerWidget::OnSelectionTextCommitted)
		.IsReadOnly(true)
		.Text(FText::FromString(FULangConversionUtils::ULangStrToFString(Name)))
		.HighlightText(Query);

	TSharedPtr<SWidget> Content;
	TSharedPtr<SImage> Icon;
	TSharedPtr<SImage> WidgetEntryCheckoutStateIcon;

	if (InNode->Path.IsEmpty())
	{
		Icon = SNew(SImage).Image(VplStyle().Blank);
	}
	else
	{	
		EditableTextBoxes.Add(InNode->Path, EditableTextBox);

		switch (InNode->ItemType)
		{
			case EDirectoryViewItemType::Directory:
			{
				Icon = SNew(SImage).Image(VplStyle().ClosedFolderIcon);
				break;
			}
			case EDirectoryViewItemType::ProjectFile:
			{
				Icon = SNew(SImage).Image(VplStyle().pkg_icon);
				break;
			}
			case EDirectoryViewItemType::VerseFile:
			{
				Icon = SNew(SImage).Image(VplStyle().enum_icon);
				break;
			}
			case EDirectoryViewItemType::ModuleFile:
			{
				Icon = SNew(SImage).Image(VplStyle().module_icon);
				break;
			}
			case EDirectoryViewItemType::ModuleDirectory:
			{
				Icon = SNew(SImage).Image(VplStyle().ClosedFolderIcon);
				break;
			}
			case EDirectoryViewItemType::PackageFile:
			{
				Icon = SNew(SImage).Image(VplStyle().pkg_icon);
				break;
			}
			case EDirectoryViewItemType::File:
			{
				Icon = SNew(SImage).Image(VplStyle().OptionalSymbol);
				break;
			}
			default:
			{
				Icon = SNew(SImage).Image(VplStyle().OptionalSymbol);
				break; 
			}
		}

		Icon->SetColorAndOpacity(FSlateColor::UseForeground());
	}

	FText ToolTipText; 

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
	if (ISourceControlModule::Get().IsEnabled())
	{
		TSharedPtr<ISourceControlState> FileState;
		FString P4Path = FULangConversionUtils::ULangStrToFString(InNode->Path);
		const bool bIsFile = IFileManager::Get().FileExists(*P4Path);
		if (bIsFile)
		{
			FileState = ISourceControlModule::Get().GetProvider().GetState(*P4Path, EStateCacheUsage::Use);
		}

		if (FileState.IsValid())
		{
			WidgetEntryCheckoutStateIcon = SNew(SImage).Image(FileState->GetIcon().GetSmallIcon());
			ToolTipText = FileState->GetDisplayTooltip();
		}
	}
#endif 
	
	Content =
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left).AutoWidth()
		[
			WidgetEntryCheckoutStateIcon.IsValid() ? WidgetEntryCheckoutStateIcon.ToSharedRef() : SNew(SImage).Visibility(EVisibility::Collapsed)
		]
		+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left).AutoWidth().Padding(ItemPadding)
		[
			Icon.ToSharedRef()
		]
		+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left)
		[
			EditableTextBox.ToSharedRef()
		];

		if (!ToolTipText.IsEmpty())
		{
			Content->SetToolTipText(ToolTipText);
		}

	ensure(Content.IsValid());
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			Content.IsValid() ? Content.ToSharedRef() : SNew(SHorizontalBox)
		];
}

TSharedRef<SWidget> SCodeOutlinerWidget::MakeWidgetForNode(const FVstTreeItemType& InNode, const TArray<FString>& CheckedOutFiles)
{
	using namespace Verse;

	TSharedPtr<SWidget> Content;
	FText ContentText;

	enum EIdImage
	{
		FN, ENUM, ENUM_ID, CLASS, VAR, VAL, MODULE, PACKAGE, UNSET
	};

	TSharedPtr<SImage> WidgetEntryCheckoutStateIcon;

	EIdImage ImageId = EIdImage::UNSET;
	switch (InNode->GetElementType())
	{
	case Vst::NodeType::Snippet:
	{
		ImageId = EIdImage::ENUM;

		const Vst::TNodeRef<Vst::Snippet>& InSnippetNode = InNode.As<Vst::Snippet>();
		const FString Path = FULangConversionUtils::ULangStrToFString(InSnippetNode->_Path);
		const FString FileName = (FPaths::GetCleanFilename(Path));
		ContentText = FText::FromString(FileName);

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		if (ISourceControlModule::Get().IsEnabled())
		{
			const TSharedPtr<ISourceControlState> FileState = ISourceControlModule::Get().GetProvider().GetState(Path, EStateCacheUsage::Use);
			if (FileState.IsValid())
			{
				WidgetEntryCheckoutStateIcon = SNew(SImage).Image(FileState->GetIcon().GetSmallIcon());
			}
		}
#endif
		break;
	}
	case Vst::NodeType::Project:
	{
		ImageId = EIdImage::UNSET;
		const Vst::TNodeRef<Vst::Project>& InProjectNode = (InNode.As<Vst::Project>());
		FString Name = FULangConversionUtils::ULangStrToFString(InProjectNode->_Name);
		ContentText = FText::FromString(Name.Append(" Project"));
		break;
	}
	case Vst::NodeType::Module:
	{
		ImageId = EIdImage::MODULE;
		const Vst::TNodeRef<Vst::Module>& InModuleNode = (InNode.As<Vst::Module>());
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InModuleNode->_Name));
		const FString Path = FULangConversionUtils::ULangStrToFString(InModuleNode->_FilePath);
#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
		if (ISourceControlModule::Get().IsEnabled())
		{
			const TSharedPtr<ISourceControlState> FileState = ISourceControlModule::Get().GetProvider().GetState(Path, EStateCacheUsage::Use);
			if (FileState.IsValid())
			{
				WidgetEntryCheckoutStateIcon = SNew(SImage).Image(FileState->GetIcon().GetSmallIcon());
			}
		}
		else if (const bool bIsCheckedOut = CheckedOutFiles.Contains(Path))
		{
			WidgetEntryCheckoutStateIcon = SNew(SImage).Image(VplStyle().CheckOutIcon);
		}
#endif
		break;
	}
	case Vst::NodeType::Package:
	{
		ImageId = EIdImage::PACKAGE;
		const auto& InIdentifierNode = (InNode.As<Vst::Package>());
		CUTF8StringBuilder Name(InIdentifierNode->_Name);
		Name.Append(" ");
		Name.Append(FULangConversionUtils::TCharToULangStr(UTF8_TO_TCHAR(InNode->GetElementName())));
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(Name.MoveToString()));
		break;
	}
	case Vst::NodeType::Assignment:
	{
		const Vst::TNodeRef<Vst::Node>& Child0 = InNode->AccessChildren()[0];
		if (Child0->HasNewLinesAfter())
		{
			if (InNode->AccessChildren().Last()->IsA<Vst::Clause>() && Child0->GetElementType() == Vst::NodeType::TypeSpec)
			{
				const Vst::TNodeRef<Vst::Node>& Child00 = Child0->AccessChildren()[0];
				if (Child00->GetElementType() == Vst::NodeType::PrePostCall)
				{
					const Vst::TNodeRef<Vst::Node>& Child000 = Child00->AccessChildren()[0];
					if (Child000->GetElementType() == Vst::NodeType::Identifier)
					{
						ImageId = EIdImage::FN;
						const auto& Id = Child000->As<Vst::Identifier>();
						ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(Id.GetSourceText()));
						break;
					}
				}
			}
		}

		const Vst::TNodeRef<Vst::Node> SecondToLastChild = InNode->AccessChildren()[InNode->AccessChildren().Num() - 2];
		Vst::TNodeRef<Vst::Node> FirstChild = InNode->AccessChildren()[0];

		if (FirstChild->GetElementType() == Vst::NodeType::TypeSpec)
		{
			if (FirstChild->AccessChildren()[0]->GetElementType() == Vst::NodeType::PrePostCall)
			{
				FirstChild = FirstChild->AccessChildren()[0];
			}

			const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(FirstChild->AccessChildren()[0].Get());
			ImageId = EIdImage::VAR;
			ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
			break;
		}

		if (SecondToLastChild->GetElementType() != Vst::NodeType::TypeSpec)
		{
			if (SecondToLastChild->AccessChildren().Num() && SecondToLastChild->AccessChildren()[0]->GetElementType() == Vst::NodeType::PrePostCall)
			{
				FirstChild = FirstChild->AccessChildren()[0];
			}

			if (FirstChild->GetElementType() == Vst::NodeType::Identifier)
			{
				const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(FirstChild.Get());
				ImageId = EIdImage::VAR;
				ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
				break;
			}
		}

		if (SecondToLastChild->GetElementType() != Vst::NodeType::PrePostCall)
		{
			if (SecondToLastChild->AccessChildren().Num() > 0 && SecondToLastChild->AccessChildren()[0]->GetElementType() == Vst::NodeType::Identifier)
			{
				const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(SecondToLastChild->AccessChildren()[0].Get());
				ImageId = EIdImage::FN;
				ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
				break;
			}
		}

		if (FirstChild->GetElementType() == Vst::NodeType::PrePostCall)
		{
			if (FirstChild->AccessChildren().Num() > 1 && FirstChild->AccessChildren()[0]->GetElementType() == Vst::NodeType::Identifier && FirstChild->AccessChildren()[1]->GetElementType() == Vst::NodeType::Clause)
			{
				const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(FirstChild->AccessChildren()[0].Get());
				ImageId = EIdImage::FN;
				ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
				break;
			}
		}

		if (SecondToLastChild->GetElementType() != Vst::NodeType::Identifier)
		{
			ImageId = EIdImage::FN;
			ContentText = FText::FromString(UTF8_TO_TCHAR(InNode->GetElementName()));
			break;
		}

		const Vst::Identifier& IdentifierNode = *static_cast<Vst::Identifier*>(SecondToLastChild.Get());
		const Vst::TNodeRef<Vst::Node> LastChild = InNode->AccessChildren()[InNode->AccessChildren().Num() - 1];
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(IdentifierNode.GetSourceText()));

		if (LastChild->GetElementType() == Vst::NodeType::Macro)
		{
			const Vst::TNodeRef<Vst::Node>& Child0OfLastChild = LastChild->AccessChildren()[0];
			if (Child0OfLastChild->GetElementType() == Vst::NodeType::Identifier)
			{
				const Vst::Identifier& LastChildOfLastChildAsIdent = *static_cast<Vst::Identifier*>(Child0OfLastChild.Get());
				FString TypeName = *FULangConversionUtils::ULangStrToFString(LastChildOfLastChildAsIdent.GetSourceText());
				if (TypeName.Equals("enum"))
				{
					ImageId = EIdImage::ENUM;
				}
				else if (TypeName.Equals("class"))
				{
					ImageId = EIdImage::CLASS;
				}
			}
		}
		else if (InNode->AccessChildren()[0]->GetElementType() == Vst::NodeType::Identifier || InNode->AccessChildren()[0]->GetElementType() == Vst::NodeType::TypeSpec)
		{
			ImageId = EIdImage::VAR;
		}
		break;
	}

	case Vst::NodeType::Identifier:
	{
		if (InNode->AccessParent() && InNode->AccessParent()->GetElementType() == Vst::NodeType::Clause
			&& InNode->AccessParent()->AccessParent() && InNode->AccessParent()->AccessParent()->GetElementType() == Vst::NodeType::Macro)
		{
			const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(InNode.Get());
			ImageId = EIdImage::ENUM_ID;
			ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
		}
		else
		{
			const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(InNode.Get());
			ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
		}
		break;
	}

	case Vst::NodeType::IntLiteral:
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InNode->As<Verse::Vst::IntLiteral>().GetStringValue()));
		break;

	case Vst::NodeType::FloatLiteral:
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InNode->As<Verse::Vst::FloatLiteral>().GetStringValue()));
		break;

	case Vst::NodeType::StringLiteral:
		ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InNode->As<Verse::Vst::StringLiteral>().GetStringValue()));
		break;

	case Vst::NodeType::TypeSpec:
	{
		Vst::Identifier* InIdentifierNode = nullptr;
		if (InNode->AccessChildren()[0]->IsA<Vst::Mutation>() && InNode->AccessChildren().Num() > 1)
		{
			if (InNode->AccessChildren()[1]->IsA<Vst::Identifier>())
			{
				InIdentifierNode = InNode->AccessChildren()[1].As<Vst::Identifier>();
			}
		}
		else
		{
			if (InNode->AccessChildren()[0]->IsA<Vst::PrePostCall>())
			{
				if (InNode->AccessChildren()[0]->AccessChildren()[0]->IsA<Vst::Identifier>())
				{
					InIdentifierNode = InNode->AccessChildren()[0]->AccessChildren()[0].As<Vst::Identifier>();
				}
			}
			else
			{
				if (InNode->AccessChildren()[0]->IsA<Vst::Identifier>())
				{
					InIdentifierNode = InNode->AccessChildren()[0].As<Vst::Identifier>();
				}
			}
		}

		ImageId = EIdImage::VAR;
		if (InIdentifierNode != nullptr && InIdentifierNode->IsA<Vst::Identifier>())
		{
			ContentText = FText::FromString(FULangConversionUtils::ULangStrToFString(InIdentifierNode->GetSourceText()));
		}
		break;
	}

	case Vst::NodeType::Macro:
	{
		const Vst::Identifier& InIdentifierNode = *static_cast<Vst::Identifier*>(InNode->AccessChildren()[0].Get());
		const FString SourceText = FString(FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()));
		ContentText = FText::FromString(SourceText);

		ImageId = EIdImage::VAR;
		if (SourceText.Equals("using"))
		{
			ImageId = EIdImage::VAL;
		}
		break;
	}

	case Vst::NodeType::Clause:
	{
		if (InNode->AccessParent() && InNode->AccessParent()->IsA<Verse::Vst::PrePostCall>())
		{
			ContentText = VstTreeWidget_Impl::DecodeTag(*InNode.Get());
		}
		else
		{
			ContentText = FText::FromString(UTF8_TO_TCHAR(InNode->GetElementName()));
		}
		break;
	}
	default:
	{
		ContentText = FText::FromString(UTF8_TO_TCHAR(InNode->GetElementName()));
		break;
	}
	};

	if (ImageId != EIdImage::UNSET)
	{
		TSharedPtr<SImage> Icon;
		switch (ImageId)
		{
		case EIdImage::CLASS:
			Icon = SNew(SImage).Image(VplStyle().class_icon);
			break;
		case EIdImage::ENUM:
			Icon = SNew(SImage).Image(VplStyle().enum_icon);
			break;
		case EIdImage::ENUM_ID:
			Icon = SNew(SImage).Image(VplStyle().enum_icon_list);
			break;
		case EIdImage::FN:
			Icon = SNew(SImage).Image(VplStyle().fn_icon);
			break;
		case EIdImage::VAR:
			Icon = SNew(SImage).Image(VplStyle().val);
			break;
		case EIdImage::MODULE:
			Icon = SNew(SImage).Image(VplStyle().module_icon);
			break;
		case EIdImage::PACKAGE:
			Icon = SNew(SImage).Image(VplStyle().pkg_icon);
			break;
		case EIdImage::VAL:
			Icon = SNew(SImage).Image(VplStyle().var);
			break;
		case EIdImage::UNSET:
		default:
			Icon = SNew(SImage).Image(VplStyle().Blank);
			break;
		}

		Icon->SetColorAndOpacity(FLinearColor(.8f, .8f, .8f, 1.0f));

		TSharedRef<SInlineEditableTextBlock> EditableTextBox = SNew(SInlineEditableTextBlock)
			.OnTextCommitted(this, &SCodeOutlinerWidget::OnSelectionTextCommitted)
			.IsReadOnly(true)
			.Text(ContentText)
			.HighlightText(Query);

		if (!InNode->GetSnippetPath().IsEmpty())
		{
			EditableTextBoxes.Add(InNode->GetSnippetPath(), EditableTextBox);
		}

		Content =
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left).AutoWidth()
			[
				WidgetEntryCheckoutStateIcon.IsValid() ? WidgetEntryCheckoutStateIcon.ToSharedRef() : SNew(SImage).Visibility(EVisibility::Collapsed)
			]
			+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left).AutoWidth().Padding(3.0f)
			[
				Icon.IsValid() ? Icon.ToSharedRef() : SNew(SImage).Visibility(EVisibility::Hidden)
			]
			+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Left)
			[
				EditableTextBox
			];
	}
	else
	{
		Content = SNew(STextBlock)
			.Text(ContentText);
	}

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			Content.IsValid() ? Content.ToSharedRef() : SNew(SHorizontalBox)
		];
}

void SCodeOutlinerWidget::DirectSelect(Verse::Vst::TNodeRef<Verse::Vst::Node> InNode)
{
	VstTreeViewWidget->RequestNavigateToItem(InNode);
}

TArray<uLang::CUTF8StringView> SCodeOutlinerWidget::GetSelectedItemPaths() const
{
	TArray<uLang::CUTF8StringView> ItemPaths;
	if (DirectoryTreeViewWidget.IsValid())
	{
		TArray<TSharedPtr<FDirectoryViewItem>> SelectedItems = DirectoryTreeViewWidget->GetSelectedItems();
		ItemPaths.Reserve(SelectedItems.Num());
		for (const TSharedPtr<FDirectoryViewItem>& Item : SelectedItems)
		{
			ItemPaths.Add(Item->Path.ToStringView());
		}
	}
	return ItemPaths;
}

SCodeOutlinerWidget::~SCodeOutlinerWidget()
{
	if (VplModel.IsValid())
	{
		VplModel->GetDataSource()->OnDataUpdate().RemoveAll(this);
		VplModel->OnStructureChanged().RemoveAll(this);
	}
}

void SCodeOutlinerWidget::RebuildTree()
{
	if(CodeOutlinerViewType == ECodeOutlinerViewType::FilesAndDirectoriesOnly)
	{
		DirectoryTreeViewWidget->RequestTreeRefresh();
		DirectoryTreeViewWidget->RebuildList();
	}
	else if (CodeOutlinerViewType == ECodeOutlinerViewType::SymbolsOnly)
	{
		VstTreeViewWidget->RequestTreeRefresh();
		VstTreeViewWidget->RebuildList();
	}
	else
	{
		ensure(false);
	}
}

void SCodeOutlinerWidget::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (bShouldRefresh)
	{
		RebuildTree();
		bShouldRefresh = false; 
	}
}

#if WITH_EDITOR
void SCodeOutlinerWidget::OnSourceControlProviderChanged(ISourceControlProvider& OldProvider, ISourceControlProvider& NewProvider)
{
	OldProvider.UnregisterSourceControlStateChanged_Handle(SourceControlStateChangedDelegateHandle);
	SourceControlStateChangedDelegateHandle = NewProvider.RegisterSourceControlStateChanged_Handle(FSourceControlStateChanged::FDelegate::CreateSP(this, &SCodeOutlinerWidget::OnSourceControlStateChanged));

	bShouldRefresh = true;
}
#endif

void SCodeOutlinerWidget::OnSourceControlStateChanged()
{
	bShouldRefresh = true;
}

// Return the first instance of a Snippet
static Verse::Vst::TNodePtr<Verse::Vst::Node> FindFirstSnippet(const Verse::Vst::TNodePtr<Verse::Vst::Node>& InNode)
{
	if (InNode.IsValid())
	{
		if (const Verse::Vst::Node::NodeArray& Children = InNode->GetChildren(); Children.Num() > 0)
		{
			const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child = Children[0];
			if (Child->IsA<Verse::Vst::Snippet>())
			{
				return Child;
			}
			return FindFirstSnippet(Child);
		}
	}

	return nullptr;
}

// Return the first instance of a Snippet that contains the Query 
TSharedPtr<FDirectoryViewItem> FindFirstSnippetContainingQuery(const TSharedPtr<FDirectoryViewItem>& InNode, const TSet<TSharedRef<FDirectoryViewItem>>& ItemsWithDescendantContainingQuery)
{
	if (InNode.IsValid() && ItemsWithDescendantContainingQuery.Contains(InNode.ToSharedRef()))
	{
		for (const TSharedRef<FDirectoryViewItem>& Child : InNode->Children)
		{
			if (ItemsWithDescendantContainingQuery.Contains(Child))
			{
				if (uLang::CSourceFileProject::IsSnippetFile(Child->Path))
				{
					return Child;
				}

				return FindFirstSnippetContainingQuery(Child, ItemsWithDescendantContainingQuery);
			}
		}
	}

	return nullptr;
}

// Recursively crawl a vst tree, identifying all nodes that contain search query
bool DetermineNodesContainingQuery(const Verse::Vst::TNodePtr<Verse::Vst::Node>& InNode, const FText& InQuery, TArray<Verse::Vst::TNodeRef<Verse::Vst::Node>>& NodesWithDescendantContainingQuery)
{
	if (!InNode.IsValid())
	{
		return false;
	}

	// TODO - global search:: Pull out the logic populating the names in the treeview into a function, and use that here
	bool bContainsQuery = false; 
	if (InNode->IsA<Verse::Vst::Snippet>())
	{
		const Verse::Vst::TNodePtr<Verse::Vst::Snippet>& InSnippetNode = InNode.As<Verse::Vst::Snippet>();
		const uLang::CUTF8StringView FileName = uLang::FilePathUtils::GetNameFromFileOrDir(InSnippetNode->_Path);
		bContainsQuery = FileName.ContainsCaseIndependent(FULangConversionUtils::FStringToULangStr(InQuery.ToString()));
	}
	else if (InNode->IsA<Verse::Vst::Module>())
	{
		const Verse::Vst::TNodePtr<Verse::Vst::Module>& InModuleNode = InNode.As<Verse::Vst::Module>();
		bContainsQuery = InModuleNode->_Name.ToStringView().ContainsCaseIndependent(FULangConversionUtils::FStringToULangStr(InQuery.ToString()));
	}
	else if (InNode->IsA<Verse::Vst::Package>())
	{
		const Verse::Vst::TNodePtr<Verse::Vst::Package>& InPackageNode = InNode.As<Verse::Vst::Package>();
		FString Name = FULangConversionUtils::ULangStrToFString(InPackageNode->_Name);
		bContainsQuery = InPackageNode->_Name.ToStringView().ContainsCaseIndependent(FULangConversionUtils::FStringToULangStr(InQuery.ToString()));
	}

	bool bChildContainsQuery = false;
	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->AccessChildren())
	{
		bChildContainsQuery |= DetermineNodesContainingQuery(Child, InQuery, NodesWithDescendantContainingQuery);
	}

	if (bChildContainsQuery || bContainsQuery)
	{
		NodesWithDescendantContainingQuery.Add(InNode.AsRef());
		return true; 
	}

	return false; 
}

bool DetermineItemsContainingQuery(const TSharedRef<FDirectoryViewItem>& InTreeItem, const FText& InQuery, TSet<TSharedRef<FDirectoryViewItem>>& ItemsWithDescendantContainingQuery)
{
	TArray<TSharedRef<FDirectoryViewItem>> ItemsContainingQuery;
	TArray<TSharedRef<FDirectoryViewItem>> Stack;
	Stack.Push(InTreeItem);

	while (!Stack.IsEmpty())
	{
		const TSharedRef<FDirectoryViewItem> CurrentItem = Stack.Pop();
		const uLang::CUTF8StringView FileName = uLang::FilePathUtils::GetNameFromFileOrDir(CurrentItem->Path);
		if (FileName.ContainsCaseIndependent(FULangConversionUtils::FStringToULangStr(InQuery.ToString())))
		{
			ItemsContainingQuery.Push(CurrentItem);
			ItemsWithDescendantContainingQuery.Add(CurrentItem);
		}
		for (TSharedRef<FDirectoryViewItem>& Child : CurrentItem->Children)
		{
			Stack.Add(Child);
		}
	}

	for (TSharedRef<FDirectoryViewItem> CurrentItemContainingQuery : ItemsContainingQuery)
	{
		TSharedPtr<FDirectoryViewItem> ItemAncestor = CurrentItemContainingQuery;
		while (ItemAncestor != InTreeItem)
		{
			ItemsWithDescendantContainingQuery.Add(ItemAncestor.ToSharedRef());
			if (!ItemAncestor->Parent)
			{
				break;
			}

			ItemAncestor = ItemAncestor->Parent;
		}
	}

	return ItemsWithDescendantContainingQuery.Num() > 0;
}

using CExpansionVisitor = TFunction<bool(TSharedPtr<FDirectoryViewItem>, int32 /*Depth*/)>;


void ExpandChildren(TSharedPtr<STreeView<TSharedPtr<FDirectoryViewItem>>> VstTreeViewWidget, const TSharedPtr<FDirectoryViewItem>& Item, int32 ExpandedDepth, const CExpansionVisitor& Visitor)
{
	if (!Visitor(Item, ExpandedDepth))
	{
		return;
	}

	if (!Item.IsValid())
	{
		return;
	}

	for (const TSharedRef<FDirectoryViewItem>& VstNodeInner : Item->Children)
	{
		VstTreeViewWidget->SetItemExpansion(VstNodeInner, VstNodeInner->bExpand); // Default is to expand, but some nodes force no expand
		ExpandChildren(VstTreeViewWidget, VstNodeInner, ExpandedDepth+1, Visitor);
	}
}

void ExpandChildren(TSharedPtr<STreeView<TSharedPtr<FDirectoryViewItem>>> VstTreeViewWidget, const TSharedPtr<FDirectoryViewItem>& Item, const CExpansionVisitor& Visitor)
{
	ExpandChildren(VstTreeViewWidget, Item, 0, Visitor);
}

void ExpandChildren(TSharedPtr<STreeView<TSharedPtr<FDirectoryViewItem>>> VstTreeViewWidget, const TSharedPtr<FDirectoryViewItem>& Item)
{
	if (!Item.IsValid())
	{
		return;
	}

	for (const TSharedRef<FDirectoryViewItem>& VstNodeInner : Item->Children)
	{
		VstTreeViewWidget->SetItemExpansion(VstNodeInner, true);
		ExpandChildren(VstTreeViewWidget, VstNodeInner);
	}
}

void ExpandChildren(TSharedPtr<STreeView<FVstTreeItemType>> VstTreeViewWidget, const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode)
{
	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNodeInner : VstNode->AccessChildren())
	{
		VstTreeViewWidget->SetItemExpansion(VstNodeInner, true);
		ExpandChildren(VstTreeViewWidget, VstNodeInner);
	}
}

void SCodeOutlinerWidget::Construct(const FArguments& Args, const TSharedPtr<Verse::CVplModel>& InVplModel, const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected InOnDirTreeItemSelected, FOnVstNodeRequested InOnVstNodeRequested)
{
	VplModel = InVplModel;
	ProjectVst = InProjectVst;
	OnDirItemSelected = InOnDirTreeItemSelected;
	OnVstNodeRequested = InOnVstNodeRequested;
	SourceControlHelper = InSourceControlHelper;
	CodeOutlinerViewType = Args._InView;

	UpdateProjectName(InProjectVst);

#if WITH_EDITOR
	// Register source control callbacks 
	ISourceControlModule& SCCModule = ISourceControlModule::Get();
	SCCModule.RegisterProviderChanged(FSourceControlProviderChanged::FDelegate::CreateSP(this, &SCodeOutlinerWidget::OnSourceControlProviderChanged));
	SourceControlStateChangedDelegateHandle = SCCModule.GetProvider().RegisterSourceControlStateChanged_Handle(FSourceControlStateChanged::FDelegate::CreateSP(this, &SCodeOutlinerWidget::OnSourceControlStateChanged));
	bShouldRefresh = true;
#endif

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(2.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(.5f)
			[
				SAssignNew(HeaderBox, SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().HAlign(EHorizontalAlignment::HAlign_Left).VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(SImage).Image(VplStyle().FileIcon)
				]
				+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center)
				[
					SAssignNew(HeaderText, STextBlock)
				]
			]
			+ SHorizontalBox::Slot().HAlign(EHorizontalAlignment::HAlign_Left).Padding(FMargin(2.0f)).AutoWidth()
			[
				SNew(SSearchBox).MinDesiredWidth(80.0f)
				.Visibility(EVisibility::Visible)
				.HintText(LOCTEXT("FilterSearch", "Search..."))
				.ToolTipText(LOCTEXT("FilterSearchHint", "Type here to search (pressing enter selects the results)"))
				// On Text Changed, refresh search results
				.OnTextChanged_Lambda([this](const FText& InText){
					Query = InText;
					ItemsWithDescendantContainingQuery.Empty();

					for (const TSharedPtr<FDirectoryViewItem>& RootItem : SourceDirectories)
					{
						if (!Query.IsEmpty() && RootItem.IsValid())
						{
							DetermineItemsContainingQuery(RootItem.ToSharedRef(), Query, ItemsWithDescendantContainingQuery);
							ExpandChildren(DirectoryTreeViewWidget, RootItem);
						}
						else
						{
							// TODO: determine how many\depth to show, idealy opening everything except submodules
							ExpandChildren(DirectoryTreeViewWidget, RootItem);
						}
					}
					
					DirectoryTreeViewWidget->RebuildList();
				})
				// On Enter, open 1st search result
				.OnTextCommitted_Lambda([this](const FText& InText, ETextCommit::Type CommitType) {
					if (SourceDirectories.Num() > 0)
					{
						const TSharedPtr<FDirectoryViewItem>& RootItem = SourceDirectories[0];
						TSharedPtr<FDirectoryViewItem> FirstResult = FindFirstSnippetContainingQuery(RootItem, ItemsWithDescendantContainingQuery);
						OnTreeSelectionChanged(FirstResult, ESelectInfo::Direct);
					}
				})
				.AddMetaData(FDriverMetaData::Id(IVersaTilesIde::VisualVerseCodeOutlinerSearchBoxName))
			]
			+ SHorizontalBox::Slot().HAlign(EHorizontalAlignment::HAlign_Center).VAlign(EVerticalAlignment::VAlign_Center)
			[
				SAssignNew(QuickAccessToolbar, SHorizontalBox)
				+ SHorizontalBox::Slot().HAlign(EHorizontalAlignment::HAlign_Left).AutoWidth().AutoWidth()
				[
					SNew(SCheckBox).Padding(FMargin(2.0f)).HAlign(EHorizontalAlignment::HAlign_Left)
					.IsChecked(this, &SCodeOutlinerWidget::FilterCheckBoxState)
					.OnCheckStateChanged(this, &SCodeOutlinerWidget::OnFilterCheckboxStateChange)
					.ToolTipText(LOCTEXT("FilterCheckBoxHint", "Hides all directories that do not contain .verse files"))
				]
				+ SHorizontalBox::Slot().VAlign(EVerticalAlignment::VAlign_Center).HAlign(EHorizontalAlignment::HAlign_Right).AutoWidth()
				[
					SNew(STextBlock)
					.Text(LOCTEXT("HideEmptyDirectories", "Hide Empty Directories"))
				]
			]
				
		]
		+ SVerticalBox::Slot()
			[
				SAssignNew(DirectoryTreeViewWidget, STreeView<TSharedPtr<FDirectoryViewItem>>)
				.TreeItemsSource(&SourceDirectories)

				.OnGenerateRow_Lambda([this](const TSharedPtr<FDirectoryViewItem>& InNode, const TSharedRef<STableViewBase>& InOwnerTable)
					{
						TSharedPtr<SWidget> EntryNode;

						EntryNode = MakeWidgetForDirectoryItem(InNode, GetSourceControlHelper()->CheckedOutFiles);
						return SNew(STableRow<TSharedPtr<FDirectoryViewItem>>, InOwnerTable)
							[
								EntryNode.ToSharedRef()
							];
					})
				.OnGetChildren_Lambda([this](const TSharedPtr<FDirectoryViewItem>& InNode, TArray<TSharedPtr<FDirectoryViewItem>>& OutChildren)
					{				
						for (const TSharedRef<FDirectoryViewItem>& ChildTreeItem : InNode->Children)
						{
							if (Query.IsEmpty() ||ItemsWithDescendantContainingQuery.Contains(ChildTreeItem))
							{
								OutChildren.Add(ChildTreeItem);
							}
						}
					})
				.OnContextMenuOpening_Raw(this, &SCodeOutlinerWidget::OnDirTreeContextMenuOpening)
				.OnSelectionChanged_Raw(this, &SCodeOutlinerWidget::OnTreeSelectionChanged)
				.OnMouseButtonDoubleClick_Raw(this, &SCodeOutlinerWidget::OnDirTreeSelectionChangedDoubleClick)
				.SelectionMode(ESelectionMode::Single)
				.Visibility(CodeOutlinerViewType == ECodeOutlinerViewType::FilesAndDirectoriesOnly ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed)
			]
		+ SVerticalBox::Slot()
			[
				SAssignNew(VstTreeViewWidget, STreeView<FVstTreeItemType>)
				.TreeItemsSource(&TreeItemsSource)
				.OnGetChildren_Lambda([&](const FVstTreeItemType& InNode, TArray<FVstTreeItemType>& OutChildren)
				{
					if (InNode->IsA<Verse::Vst::Assignment>() && InNode->GetChildren().Num() > 0 && InNode->GetChildren().Last()->IsA<Verse::Vst::Macro>())
					{
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren().Last()->GetChildren().Last()->GetChildren())
						{
							OutChildren.Add(Child);
						}
					}
					else if (InNode->IsA<Verse::Vst::Package>() && InNode->GetChildren().Num() > 0)
					{
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren().Last()->GetChildren().Last()->GetChildren())
						{
							OutChildren.Add(Child);
						}
					}
					else if (InNode->IsA<Verse::Vst::Snippet>())
					{
						// Do not add children of Snippets for the Project Explorer View
						return; 
					}
					else if (InNode->IsA<Verse::Vst::Project>())
					{
						// Add Primary project first 
						Verse::Vst::TNodePtr<Verse::Vst::Node> FoundNode;
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren())
						{
							if (Child->IsA<Verse::Vst::Package>())
							{
								const Verse::Vst::TNodePtr<Verse::Vst::Package>& InPackageNode = Child.As<Verse::Vst::Package>();
								const uLang::CUTF8String& PackageName = uLang::FilePathUtils::GetFileName(InPackageNode->_Name);
								if (PackageName == ProjectName)
								{
									for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& PackageChild : Child->GetChildren())
									{
										OutChildren.Add(PackageChild);
									}

									FoundNode = Child;
									break;
								}
							}
						}

						// Add the rest of the projects, excluding the prioritized one
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren())
						{
							if (!FoundNode.IsValid() || (FoundNode.IsValid() && Child != FoundNode))
							{
								if (Child->IsA<Verse::Vst::Package>())
								{
									for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& PackageChild : Child->GetChildren())
									{
										OutChildren.Add(PackageChild);
									}
								}
								else
								{
									OutChildren.Add(Child);
								}
							}
						}

						return;
					}
					else
					{
						if (InNode->GetAux().IsValid())
						{
							OutChildren.Add(InNode->GetAux().AsRef());
						}

						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren())
						{
							if (Child->IsA<Verse::Vst::Package>())
							{
								// We want to hide the SolIdeDataSources project
								// TODO: this project should never exist?
								const Verse::Vst::TNodePtr<Verse::Vst::Package>& InIdentifierNode = (Child.As<Verse::Vst::Package>());
									
								if (InIdentifierNode->_Name != ISolIdeDataSource::DefaultDataSourceName)
								{
									if (Query.IsEmpty() || NodesWithDescendantContainingQuery.Contains(Child))
									{
										OutChildren.Add(Child);
									}
								}
							}

							// Skip showing these node types in the code outliner, rather just extract their children
							else if (Child->IsA<Verse::Vst::Clause>() || Child->IsA<Verse::Vst::PrePostCall>())
							{
								for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& GrandChild : Child->GetChildren())
								{
									if (GrandChild.IsValid())
									{
										OutChildren.Add(GrandChild);
									}
								}
							}
								
							else if (Query.IsEmpty() || NodesWithDescendantContainingQuery.Contains(Child))
							{
								OutChildren.Add(Child);
							}
						}
					}
				})
				.OnGenerateRow_Lambda([this](const FVstTreeItemType& InNode, const TSharedRef<STableViewBase>& InOwnerTable)
					{
						TSharedPtr<SWidget> EntryNode;
						EntryNode = MakeWidgetForNode(InNode, GetSourceControlHelper()->CheckedOutFiles);
						return SNew(STableRow<FVstTreeItemType>, InOwnerTable)
							[
								EntryNode.ToSharedRef()
							];
					})
				.SelectionMode(ESelectionMode::Single)
				.OnContextMenuOpening_Raw(this, &SCodeOutlinerWidget::OnVstTreeContextMenuOpening)
				.Visibility(CodeOutlinerViewType == ECodeOutlinerViewType::SymbolsOnly ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed)
				.OnMouseButtonDoubleClick_Raw(this, &SCodeOutlinerWidget::OnVstTreeSelectionChangedDoubleClick)
		]
	];		

	ModelViewSetup();

	if (CodeOutlinerViewType == ECodeOutlinerViewType::SymbolsOnly)
	{
		if (ProjectVst.IsValid())
		{
			RefreshCodeOutlinerModel(ProjectVst->GetChildren());
		}
		else if (VplModel.IsValid())
		{
			RefreshCodeOutlinerModel(VplModel->GetProgramSnippet().GetVst()->GetChildren());
		}
	}
	else if (CodeOutlinerViewType == ECodeOutlinerViewType::FilesAndDirectoriesOnly)
	{
		if (ProjectVst.IsValid())
		{
			RefreshDirectoryTreeSource(ProjectVst->_FilePath);
		}
	}
}

void SCodeOutlinerWidget::RefreshCodeOutlinerModel(const TSharedRef<Verse::CVplModel>& InModel)
{
	ensure(InModel->GetProgramSnippet().GetVst().IsValid()); 
	VplModel = InModel;
	ModelViewSetup();
	RefreshCodeOutlinerModel(VplModel->GetProgramSnippet().GetVst()->GetChildren());
}

void SCodeOutlinerWidget::UpdateProject(const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProject) 
{
	ProjectVst = InProject; 
	UpdateProjectName(InProject);
	
	if (VplModel.IsValid())
	{
		RefreshCodeOutlinerModel(VplModel->GetProgramSnippet().GetVst()->GetChildren());
	}
	else
	{
		RefreshCodeOutlinerModel(InProject->GetChildren());
	}
}

void SCodeOutlinerWidget::UpdateProjectContentDirs(TArray<uLang::CUTF8String> InProjectContentDirs)
{
	ProjectContentDirs = MoveTemp(InProjectContentDirs);
}

// Given a list item, populates the list item and children recursively
// returns true if population occurred 
bool SCodeOutlinerWidget::PopulateChildrenForDirectoryTreeItem(const TSharedRef<FDirectoryViewItem> Item)
{
	if (EnumHasAnyFlags(ViewFilters, EViewFilters::HideEmptyDirectories) && !DirectoriesWithVerse.Contains(Item->Path))
	{
		return false;
	}

	Item->ItemType = EDirectoryViewItemType::Directory;

	TArray<uLang::CUTF8String> DirectoriesAndFiles;
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	FileSystem->IterateDirectory(Item->Path.AsCString(), false, [&DirectoriesAndFiles](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
		{
			DirectoriesAndFiles.Add(uLang::FilePathUtils::CombinePaths(Path, FileName));
			return true;
		});

	for (const uLang::CUTF8StringView& File : DirectoriesAndFiles)
	{
		uLang::CUTF8StringView Stem;
		uLang::CUTF8StringView Extension;
		uLang::FilePathUtils::SplitFileName(File, Stem, Extension);
		
		// Directory Found
		if (!FileSystem->DoesFileExist(uLang::CUTF8String(File).AsCString()))
		{
			// Hide folder generated by the level
			const uLang::CUTF8StringView DirName = uLang::FilePathUtils::GetNameFromFileOrDir(File);
			FString DirNameAsString = FULangConversionUtils::ULangStrToFString(DirName);
			if (DirNameAsString.Equals(FPackagePath::GetExternalActorsFolderName())
				|| DirNameAsString.Equals(FPackagePath::GetExternalObjectsFolderName())
				|| DirNameAsString.Equals("_INT"))
			{
				continue; 
			}

			const TSharedRef<FDirectoryViewItem> ChildItem = TSharedRef<FDirectoryViewItem>(new FDirectoryViewItem(Item));

			ChildItem->ItemType = EDirectoryViewItemType::Directory;
			ChildItem->Path = File;
			ChildItem->bIsReadOnly = Item->bIsReadOnly;

			PopulateChildrenForDirectoryTreeItem(ChildItem);
			if (EnumHasAnyFlags(ViewFilters, EViewFilters::HideEmptyDirectories))
			{
				if (DirectoriesWithVerse.Contains(ChildItem->Path))
				{
					Item->Children.Add(ChildItem);
				}
			}
			else
			{
				Item->Children.Add(ChildItem);
			}
		}
		// File Found
		else
		{
			const TSharedRef<FDirectoryViewItem> ChildItem = TSharedRef<FDirectoryViewItem>(new FDirectoryViewItem(Item));
			uLang::CUTF8StringBuilder FilePath(Item->Path);
			FilePath.Append(File);
			ChildItem->Path = File;
			ChildItem->bIsReadOnly = Item->bIsReadOnly;

			if (uLang::CSourceFileProject::IsSnippetFile(File))
			{
				ChildItem->ItemType = EDirectoryViewItemType::VerseFile;
			}
			else if (uLang::CSourceFileProject::IsModuleFile(File))
			{
				ChildItem->ItemType = EDirectoryViewItemType::ModuleFile;
				if (ChildItem->Parent.IsValid())
				{
					ChildItem->Parent->ItemType = EDirectoryViewItemType::ModuleDirectory;
				}
			}
			else if (uLang::CSourceFileProject::IsProjectFile(File))
			{
				ChildItem->ItemType = EDirectoryViewItemType::ProjectFile;
			}
			else if (uLang::CSourceFileProject::IsPackageFile(File))
			{
				ChildItem->ItemType = EDirectoryViewItemType::PackageFile;
			}
			else
			{
				ChildItem->ItemType = EDirectoryViewItemType::File;
			}

			if (ChildItem->ItemType == EDirectoryViewItemType::VerseFile)
			{
				if (OnVstNodeRequested.IsBound())
				{
					ChildItem->VstNodePtr = OnVstNodeRequested.Execute(ChildItem->Path);
				}
			}
			
			const bool bHideModuleFiles = false;
			const bool bHideNonVerseRelatedFiles = true;

			bool bFilterOutFile = false;
			if ((bHideModuleFiles && ChildItem->ItemType == EDirectoryViewItemType::ModuleFile) ||
				(bHideNonVerseRelatedFiles && ChildItem->ItemType == EDirectoryViewItemType::File))
			{
				bFilterOutFile = true;
			}

			if (!bFilterOutFile)
			{
				Item->Children.Add(ChildItem);
			}
		}
	}

	return DirectoriesAndFiles.Num() > 0;
}

bool SCodeOutlinerWidget::CheckForCaseOnlyRename(const uLang::CUTF8StringView& PathA, const uLang::CUTF8StringView& PathB) const 
{
		const FText OldModuleDirText = FText::FromString(FULangConversionUtils::ULangStrToFString(PathA));
		const FText NewModuleDirText = FText::FromString(FULangConversionUtils::ULangStrToFString(PathB));
		if (OldModuleDirText.EqualToCaseIgnored(NewModuleDirText))
		{
			// Case rename not supported for now
			const FText DialogTitle = LOCTEXT("InvalidCaseChangeFile", "Case-only rename failure");
			const FText ContentText = LOCTEXT("InvalidCaseChangeFileBody",
				"In order to change a file's case, please perform the following operations in order:\n\n- Delete the file, and commit that change.\n- Re-add the file with the intended filename and case, and commit that as a new change.");
			FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
			return true;
		}

		return false;
}

void SCodeOutlinerWidget::RefreshDirectoryTreeSource(const uLang::CUTF8StringView& NewFilePath)
{
	if (CodeOutlinerViewType == ECodeOutlinerViewType::FilesAndDirectoriesOnly)
	{
		HeaderBox->SetVisibility(EVisibility::Collapsed);
	}

	TSharedRef<FDirectoryViewItem> ProjectRootItem = TSharedRef<FDirectoryViewItem>(new FDirectoryViewItem(TSharedPtr<FDirectoryViewItem>(nullptr)));

	ProjectRootItem->Path = NewFilePath;
	ProjectRootItem->ItemType = EDirectoryViewItemType::ProjectFile;

	uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
	SourceProject = uLang::TSRef<uLang::CSourceFileProject>::New(NewFilePath, FileSystem, Diagnostics);

	SourceDirectories.Empty();
	DirectoriesWithVerse.Empty();
	
	if (EnumHasAnyFlags(ViewFilters, EViewFilters::HideEmptyDirectories))
	{
		TMap<uLang::CUTF8String, uLang::CUTF8String> DirectoryMap;
		DirectoryMap.Reserve(64);

		for (uLang::CSourceProject::SPackage& CurrentNode : SourceProject->_Packages)
		{
			const uLang::CUTF8String& PathToNode = CurrentNode._Package->GetDirPath();

			TArray<uLang::CUTF8String> DirectoryStack;
			DirectoryStack.Reserve(64);
			DirectoryStack.Add(PathToNode);
			DirectoriesWithVerse.Add(PathToNode);
			
			while (!DirectoryStack.IsEmpty())
			{
				const uLang::CUTF8String Directory = DirectoryStack.Pop();
				bool bFoundVerseFile = false;

				FileSystem->IterateDirectory(Directory.AsCString(), false, [&bFoundVerseFile, &DirectoryStack, &DirectoryMap](const uLang::CUTF8StringView& FileName, const uLang::CUTF8StringView& Path, bool bIsDirectory)
					{
						const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
						if (uLang::CSourceFileProject::IsSnippetFile(FileName))
						{
							bFoundVerseFile = true;
						}

						const uLang::CUTF8String FullPath = uLang::FilePathUtils::CombinePaths(Path, FileName);
						if (bIsDirectory)
						{
							DirectoryMap.Add(FullPath, Path);
							DirectoryStack.Add(FullPath);
						}
						return true;
					});

				if (bFoundVerseFile)
				{
					DirectoriesWithVerse.Add(Directory);
					uLang::CUTF8String CurrentDirectory = Directory;
					while (DirectoryMap.Contains(CurrentDirectory))
					{
						const uLang::CUTF8String& ParentDirectory = DirectoryMap.FindChecked(CurrentDirectory);
						DirectoriesWithVerse.Add(ParentDirectory);
						CurrentDirectory = ParentDirectory;
					}
				}
			}
		}
	}
	uLang::TMap<uLang::CUTF8String, TSharedPtr<FDirectoryViewItem>> SpecialViews;
	
	// NOTE: (yiliang.siew) We want the built-in libraries to appear after the user packages.
	::TArray<TSharedRef<FDirectoryViewItem>> BuiltInItems;
	for (uLang::CSourceProject::SPackage& CurrentNode : SourceProject->_Packages)
	{
		// If this package should be part of a amalgamated digest then shorten the path and reuse the view if it already exists.
		// This should not be done if this package _is_ the amalgamated digest.
		const uLang::CUTF8String* Amalgamated = GetBuiltInBaseName(CurrentNode._Package->GetSettings()._VersePath);
		const bool bDoAmalgamated = Amalgamated && *Amalgamated != CurrentNode._Package->GetName();
		uLang::CUTF8String PathToNode = CurrentNode._Package->GetDirPath();
		if (bDoAmalgamated)
		{
			const bool bHasVerse = DirectoriesWithVerse.Contains(PathToNode);
			const int TruncateAtIndex = PathToNode.ToStringView().RFind('/');
			PathToNode = PathToNode.ToStringView().SubView(0, TruncateAtIndex);
			if (bHasVerse)
			{
				DirectoriesWithVerse.Add(PathToNode);
			}
		}

		const uLang::CUTF8String& VersePath = CurrentNode._Package->GetSettings()._VersePath;
		const bool bIsReadOnly = CurrentNode._bReadonly;

		if (bDoAmalgamated && SpecialViews.Contains(PathToNode)) {
			TSharedRef<FDirectoryViewItem> SubdirectoryItem = SpecialViews[PathToNode].ToSharedRef();
			PopulateChildrenForDirectoryTreeItem(SubdirectoryItem);
		}
		else
		{
			TSharedRef<FDirectoryViewItem> SubdirectoryItem = TSharedRef<FDirectoryViewItem>(new FDirectoryViewItem(ProjectRootItem));
			SubdirectoryItem->Path = PathToNode;
			SubdirectoryItem->VersePath = VersePath;
			SubdirectoryItem->bIsReadOnly = bIsReadOnly;
			SubdirectoryItem->ItemType = EDirectoryViewItemType::ModuleDirectory; //top-level packages are represented by their root module, mark them as such
			PopulateChildrenForDirectoryTreeItem(SubdirectoryItem);
			if (bDoAmalgamated)
			{
				SubdirectoryItem->bExpand = false; // Don't want to expand this by default
				SpecialViews[PathToNode] = SubdirectoryItem;
				BuiltInItems.Add(SubdirectoryItem);
			}
			else
			{
				ProjectRootItem->Children.Add(SubdirectoryItem);
			}
		}
	}
	for (const TSharedRef<FDirectoryViewItem>& BuiltInItem: BuiltInItems)
	{
		ProjectRootItem->Children.Add(BuiltInItem);
	}
	
	// NOTE: (yiliang.siew) Sort the items so that the built-in packages appear after the user sources.
	SourceDirectories.Add(ProjectRootItem);
	DirectoryTreeViewWidget->SetTreeItemsSource(&SourceDirectories);
	DirectoryTreeViewWidget->SetItemExpansion(ProjectRootItem, true);

	// TODO: (Stanley.Hayes) any time the project is rebuilt, the expansion state gets reset, that expansion state needs to be persistent before we can enable a default expansion depth. 
	ExpandChildren(DirectoryTreeViewWidget, ProjectRootItem, [](TSharedPtr<FDirectoryViewItem>Item, int32 Depth) {
			return true;
		});

	DirectoryTreeViewWidget->RequestTreeRefresh();
}

void SCodeOutlinerWidget::RefreshCodeOutlinerModel(const Verse::Vst::NodeArray& NewTreeSource)
{
	TreeItemsSource.Reset(NewTreeSource.Num());

	if (CodeOutlinerViewType == ECodeOutlinerViewType::SymbolsOnly)
	{
		QuickAccessToolbar->SetVisibility(EVisibility::Collapsed);
	}

	if (CodeOutlinerViewType == ECodeOutlinerViewType::SymbolsOnly && VplModel.IsValid())
	{
		HeaderText->SetText(FText::FromString(FULangConversionUtils::ULangStrToFString(uLang::FilePathUtils::GetFileName(VplModel->GetDataSource()->GetPath()))));
	}

	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode : NewTreeSource)
	{
		TreeItemsSource.Add(VstNode);

		if (VstNode->IsA<Verse::Vst::Macro>())
		{
			const Verse::Vst::Identifier& InIdentifierNode = *static_cast<Verse::Vst::Identifier*>(VstNode->AccessChildren()[0].Get());
			if (!FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText()).Equals("using"))
			{
				VstTreeViewWidget->SetItemExpansion(VstNode, false);
			}
		}
		else
		{
			VstTreeViewWidget->SetItemExpansion(VstNode, true);
			ExpandChildren(VstTreeViewWidget, VstNode);
		}
	}

	VstTreeViewWidget->SetTreeItemsSource(&TreeItemsSource);
	VstTreeViewWidget->RequestTreeRefresh();
}

void SCodeOutlinerWidget::ModelViewSetup()
{
	if (VplModel.IsValid())
	{
		VplModel->OnStructureChanged().AddRaw(this, &SCodeOutlinerWidget::OnVstStructureChange);
		VplModel->GetDataSource()->OnDataUpdate().AddRaw(this, &SCodeOutlinerWidget::OnDataSourceChanged);
	}
}

void SCodeOutlinerWidget::OnVstStructureChange(const Verse::CStructureChangedEvent& e, bool bShouldAnimate)
{
	if (!VplModel.IsValid())
	{
		return; 
	}

	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& CurrentVstSnippet = VplModel->GetProgramSnippet().GetVst();

	// for removals, this event is triggered before the node is deleted
	// so we need to exclude it from the tree item's source
	if (e.Action() == Verse::CStructureChangedEvent::EAction::Remove &&
		e.PathToNode().Path.Num() == 1 &&
		CurrentVstSnippet->GetChildren().IsValidIndex(e.PathToNode().Path[0]))
	{
		Verse::Vst::NodeArray NewItemSource = CurrentVstSnippet->GetChildren();
		NewItemSource.RemoveAt(e.PathToNode().Path[0]);

		RefreshCodeOutlinerModel(NewItemSource);
	}
	else
	{
		RefreshCodeOutlinerModel(CurrentVstSnippet->GetChildren());
	}
}

void SCodeOutlinerWidget::OnDataSourceChanged()
{
	VstTreeViewWidget->RequestTreeRefresh();
}

TSharedPtr<SWidget> SCodeOutlinerWidget::OnVstTreeContextMenuOpening()
{
	TArray<FVstTreeItemType> SelectedItems;
	VstTreeViewWidget->GetSelectedItems(SelectedItems);

	if (SelectedItems.Num() == 0 || !SourceControlHelper.IsValid())
	{
		return nullptr;
	}

	const FVstTreeItemType& FirstSelectedItem = SelectedItems[0];

	uLang::CUTF8String SnippetPath = FirstSelectedItem->GetSnippetPath();

	// Build up the menu for a selection
	const bool bCloseAfterSelection = true;
	FMenuBuilder MenuBuilder(bCloseAfterSelection, TSharedPtr<FUICommandList>());

	if (FirstSelectedItem->IsA<Verse::Vst::Module>())
	{
		const uLang::CUTF8String Directory = uLang::FilePathUtils::GetDirectory(FirstSelectedItem.As<Verse::Vst::Module>()->_FilePath);
		const uLang::TSRef<uLang::CUnrealFileSystem> FileSystem = uLang::TSRef<uLang::CUnrealFileSystem>::New();
			
		if (FileSystem->DoesDirectoryExist(Directory.AsCString()))
		{
			MenuBuilder.BeginSection("FileOperations", LOCTEXT("FileOperationsLabel", "File Operations"));
			SourceControlHelper->AddCreateFileToMenu(MenuBuilder, Directory);
			MenuBuilder.EndSection();

			const bool bIsReadOnly = FirstSelectedItem.As<Verse::Vst::Module>()->_Name == ProjectName;
				
			MenuBuilder.BeginSection("ModuleOperations", LOCTEXT("ModuleOperationsLabel", "Module Operations"));
			SourceControlHelper->AddCreateModuleToMenu(MenuBuilder, Directory);
			if (!bIsReadOnly)
			{
				SourceControlHelper->AddRemoveDirectoryToMenu(MenuBuilder, Directory);
			}
			MenuBuilder.EndSection();

			MenuBuilder.BeginSection("OtherModuleOperations", LOCTEXT("ModuleOtherOperationsLabel", "Other Operations"));
			SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, SnippetPath);
			MenuBuilder.EndSection();

#if	VISUAL_VERSE_ENABLE_SOURCE_CONTROL
			if (!bIsReadOnly)
			{
				MenuBuilder.BeginSection("Source Control", LOCTEXT("SourceControlSectionLabel", "Revision Control"));
				SourceControlHelper->AddSourceControlOptionsToMenu(MenuBuilder, SnippetPath, false);
				MenuBuilder.EndSection();
			}
#endif
		}
		else
		{
			const FText DialogTitle = FText(LOCTEXT("DirectoryInaccessibleTitle", "Directory is inaccessible."));
			const FText ContentText = FText::Format(LOCTEXT("InaccessibleDirectoryBodyMessage", "Warning: {0} is inaccessible."), FText::FromString(FULangConversionUtils::ULangStrToFString(Directory)));

			FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);				
		}
	}

	// If we are looking at a snippet we want to add Source Control Options 
	if (FirstSelectedItem->IsA<Verse::Vst::Snippet>())
	{
		MenuBuilder.BeginSection("File Operations", LOCTEXT("FileOperationsSectionLabel", "File Operations"));
		SourceControlHelper->AddFileOperationsToMenu(MenuBuilder, SnippetPath);
		SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, SnippetPath);
		SourceControlHelper->AddOpenWithDefaultEditorToMenu(MenuBuilder, SnippetPath);
		MenuBuilder.EndSection();

		MenuBuilder.BeginSection("Source Control", LOCTEXT("SourceControlSectionLabel", "Revision Control"));
		SourceControlHelper->AddSourceControlOptionsToMenu(MenuBuilder, SnippetPath, false);
		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

TSharedPtr<SWidget> SCodeOutlinerWidget::OnDirTreeContextMenuOpening()
{
	TArray<TSharedPtr<FDirectoryViewItem>> SelectedItems;
	DirectoryTreeViewWidget->GetSelectedItems(SelectedItems);

	if (SelectedItems.Num() > 0 && SourceControlHelper.IsValid())
	{
		const TSharedPtr<FDirectoryViewItem>& FirstSelectedItem = SelectedItems[0];
		const uLang::CUTF8String& SnippetPath = FirstSelectedItem->Path;

		bool bIsSelectionUnderProjectContentDir = false;
		if (!ProjectContentDirs.IsEmpty())
		{
			const FString SelectedItemPath = FULangConversionUtils::ULangStrToFString(SnippetPath);
			for (const uLang::CUTF8String& ProjectContentDir : ProjectContentDirs)
			{
				if (SnippetPath == ProjectContentDir 
					|| FPaths::IsUnderDirectory(SelectedItemPath, FULangConversionUtils::ULangStrToFString(ProjectContentDir)))
				{
					bIsSelectionUnderProjectContentDir = true;
					break;
				}
			}
		}
		
		// in UEFN we only want to allow files under the content directory to be editable
		const bool bIsReadOnly = FirstSelectedItem->bIsReadOnly || !bIsSelectionUnderProjectContentDir;

		// Build up the menu for a selection
		const bool bCloseAfterSelection = true;
		FMenuBuilder MenuBuilder(bCloseAfterSelection, TSharedPtr<FUICommandList>());
		switch (FirstSelectedItem->ItemType)
		{
		case EDirectoryViewItemType::ProjectFile:
		{
			if (!ProjectContentDirs.IsEmpty())
			{
				MenuBuilder.BeginSection("Project Operations", LOCTEXT("ProjectOperationsSectionLabel", "Project Operations"));
				SourceControlHelper->AddNewVerseFileToProjectToMenu(MenuBuilder, ProjectContentDirs[0]);
				MenuBuilder.EndSection();
			}

			MenuBuilder.BeginSection("File Operations", LOCTEXT("FileOperationsSectionLabel", "File Operations"));
			SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, SnippetPath);
			MenuBuilder.EndSection();
			break;
		}
		case EDirectoryViewItemType::Directory: 
			ULANG_FALLTHROUGH;
		case EDirectoryViewItemType::ModuleDirectory:
		{
			// Options to for adding folders to directory, for UEFN content directory we want to allow adding to the directory, but not removing from it 
			if (!bIsReadOnly || bIsSelectionUnderProjectContentDir)
			{
				MenuBuilder.BeginSection("FileOperations", LOCTEXT("FileOperationsLabel", "File Operations"));
				SourceControlHelper->AddCreateFileToMenu(MenuBuilder, SnippetPath);
				MenuBuilder.EndSection();

				MenuBuilder.BeginSection("ModuleOperations", LOCTEXT("ModuleOperationsLabel", "Module Operations"));
				SourceControlHelper->AddCreateModuleToMenu(MenuBuilder, SnippetPath);
				MenuBuilder.EndSection();
			}

			MenuBuilder.BeginSection("Directory Operations", LOCTEXT("FileOperationsSectionLabel", "File Operations"));
			SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, SnippetPath);

			// Options to edit/delete directory
			if (!bIsReadOnly)
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("RenameDirectory", "Rename Directory"),LOCTEXT("RenameDirectoryText", "Rename this directory"), FSlateIcon(),
				FExecuteAction::CreateRaw(this, &SCodeOutlinerWidget::RenameEntryCallback, FirstSelectedItem));
				SourceControlHelper->AddRemoveDirectoryToMenu(MenuBuilder, SnippetPath);
			}

			MenuBuilder.EndSection();
			if (bIsSelectionUnderProjectContentDir)
			{
				MenuBuilder.BeginSection("Source Control", LOCTEXT("SourceControlSectionLabel", "Revision Control"));
				SourceControlHelper->AddSourceControlRefreshOptionToMenu(MenuBuilder, SnippetPath, false);
				MenuBuilder.EndSection();
			}
			break; 
		}
		case EDirectoryViewItemType::ModuleFile:
			// falls through
		case EDirectoryViewItemType::VerseFile:
		{
			MenuBuilder.BeginSection("File Operations", LOCTEXT("FileOperationsSectionLabel", "File Operations"));
			if (!bIsReadOnly)
			{
				SourceControlHelper->AddFileOperationsToMenu(MenuBuilder, SnippetPath);
			}
			
			SourceControlHelper->AddFileExplorerOptionsToMenu(MenuBuilder, SnippetPath);
			SourceControlHelper->AddOpenWithDefaultEditorToMenu(MenuBuilder, SnippetPath);

			if (!bIsReadOnly)
			{
				MenuBuilder.AddMenuEntry(LOCTEXT("RenameFile", "Rename File"),
					LOCTEXT("RevertToolTip", "Rename this file"),
					FSlateIcon(),
					FExecuteAction::CreateRaw(this, &SCodeOutlinerWidget::RenameEntryCallback, FirstSelectedItem)
				);
			}

			MenuBuilder.EndSection();

			if (!bIsReadOnly)
			{
				MenuBuilder.BeginSection("Source Control", LOCTEXT("SourceControlSectionLabel", "Revision Control"));
				SourceControlHelper->AddSourceControlOptionsToMenu(MenuBuilder, SnippetPath, false);
				MenuBuilder.EndSection();
			}
			break; 
		}
		default:
			break;
		}

		return MenuBuilder.MakeWidget();
	}

	return nullptr;
}

void SCodeOutlinerWidget::OnDirTreeSelectionChangedDoubleClick(const TSharedPtr<FDirectoryViewItem> InItem)
{
	OnDirItemSelected.ExecuteIfBound(InItem->Path);
}

void SCodeOutlinerWidget::OnVstTreeSelectionChangedDoubleClick(const FVstTreeItemType InItem)
{
	const TArray<FVstTreeItemType> SelectedNodes = VstTreeViewWidget->GetSelectedItems();

	if (!VplModel.IsValid())
	{
		if (SelectedNodes.Num() > 0)
		{
			OnVstItemSelected.ExecuteIfBound(SelectedNodes[0]);
		}
		return;
	}

	if (SelectedNodes.Num() > 0)
	{
		OnVstItemSelected.ExecuteIfBound(SelectedNodes[0]);
		VplModel->OnVstHighlighted().Broadcast(SelectedNodes[0], SelectedNodes.Last());
	}
	else if (InItem.IsValid())
	{
		OnVstItemSelected.ExecuteIfBound(InItem);
		VplModel->OnVstHighlighted().Broadcast(InItem, InItem);
	}
	else
	{
		Verse::Vst::TNodePtr<Verse::Vst::Node> NullNode;
		VplModel->OnVstHighlighted().Broadcast(NullNode, NullNode);
	}
}

void SCodeOutlinerWidget::RenameEntryCallback(const TSharedPtr<FDirectoryViewItem> InItem)
{
	SelectedItem = InItem;
	TSharedPtr<SInlineEditableTextBlock>* EditableTextbox = EditableTextBoxes.Find(InItem->Path);
	if (EditableTextbox != nullptr && EditableTextbox->IsValid())
	{
		EditableTextbox->Get()->SetReadOnly(false);
		FSlateApplication::Get().SetKeyboardFocus(EditableTextbox->ToSharedRef());
		EditableTextbox->Get()->EnterEditingMode();
	}
}

void SCodeOutlinerWidget::OnTreeSelectionChanged(const TSharedPtr<FDirectoryViewItem> InItem, const ESelectInfo::Type SelectionType)
{
	SelectedItem = InItem;
	// TODO: Update details section with information about this file 
}

void SCodeOutlinerWidget::OnSelectionTextCommitted(const FText& NewText, ETextCommit::Type CommitInfo)
{
	if (!SelectedItem.IsValid())
	{
		return;
	}

	// TODO: Remove this warning when it is not longer valid
	// Rename is a potentially destructive action at the moment
	const FText RenameWarningDialogTitle = LOCTEXT("RenamingNotSupported", "Warning: Breaking Change");
	const FText RenameWarningContentText = LOCTEXT("RenamingNotSupportedBody",
		"When you rename a Verse file or module, references in Verse devices continue to use the old Verse path. This breaks their behavior until you replace the devices. Check the log for more info on Verse Paths.\n\nSaving your project while in this state may delete broken devices. \n\nContinue this rename anyway?");
	EAppReturnType::Type RetVal = FMessageDialog::Open(EAppMsgType::YesNo, RenameWarningContentText, RenameWarningDialogTitle);
	UE_LOGF(LogCodeOutlinerWidget, Warning, "User attempted to rename a Verse file/module, this currently can cause issues with devices placed in a level. Navigate here for more information on Verse paths and modules: https://dev.epicgames.com/documentation/unreal-editor-fortnite/en/ykPq/Verse/modules-and-paths-in-verse");
	if (RetVal != EAppReturnType::Yes)
	{
		return;
	}

	const uLang::CUTF8String InputName = FULangConversionUtils::FStringToULangStr(NewText.ToString());
	const TSharedPtr<SInlineEditableTextBlock>* EditableTextbox = EditableTextBoxes.Find(SelectedItem->Path);
	if (EditableTextbox != nullptr && EditableTextbox->IsValid())
	{
		EditableTextbox->Get()->SetReadOnly(true);

		uLang::CUTF8StringBuilder NewEntryName(InputName);
		if (SelectedItem->ItemType == EDirectoryViewItemType::ModuleDirectory 
			|| SelectedItem->ItemType == EDirectoryViewItemType::Directory)
		{
			// Directory name must be a valid module name
			if (!uLang::CSourceFileProject::IsValidModuleName(InputName))
			{
				const FText DialogTitle = LOCTEXT("InvalidModuleName", "Invalid Name");
				const FText ContentText = FText::Format(LOCTEXT("InvalidModuleNameBody", "{0} is not a valid name for a module."), FText::FromString(FULangConversionUtils::ULangStrToFString(InputName)));
				FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
				return;
			}

			const uLang::CUTF8String OldModuleDirectory = SelectedItem->Path;
			const uLang::CUTF8String OldModuleParentDirectory = uLang::FilePathUtils::GetDirectory(OldModuleDirectory);
			const uLang::CUTF8String NewModuleDirectory = uLang::FilePathUtils::CombinePaths(OldModuleParentDirectory, NewEntryName);

			if (OldModuleDirectory == NewModuleDirectory)
			{
				// Same name detected, do nothing.
				return;
			}

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
			if (ISourceControlModule::Get().IsEnabled())
			{
				if (CheckForCaseOnlyRename(OldModuleDirectory, NewModuleDirectory))
				{
					return;
				}
			}
#endif

			SourceControlHelper->RenameFolder(OldModuleDirectory, NewModuleDirectory);
		}
		else if (SelectedItem->ItemType == EDirectoryViewItemType::ModuleFile
			|| SelectedItem->ItemType == EDirectoryViewItemType::VerseFile
			|| SelectedItem->ItemType == EDirectoryViewItemType::File)
		{
			const uLang::CUTF8String OldFilePath = SelectedItem->Path;
			if (OldFilePath.IsEmpty())
			{
				return;
			}

			// Expected input is "FileName" or "FileName.verse" or "Filename.vmodule"
			// In the case of no extension we derive the extension from the old file and append it to the new name 
			const bool bInputHasExtension = uLang::CSourceFileProject::IsModuleFile(InputName) || uLang::CSourceFileProject::IsSnippetFile(InputName);
			if (!bInputHasExtension)
			{
				uLang::CUTF8StringView Stem;
				uLang::CUTF8StringView Extension;
				uLang::FilePathUtils::SplitFileName(OldFilePath, Stem, Extension);

				NewEntryName.Append(Extension);
			}

			if (!uLang::CSourceFileProject::IsValidSnippetFileName(NewEntryName))
			{
				// Invalid name
				const FText DialogTitle = LOCTEXT("InvalidFileName", "Invalid Name");
				const FText ContentText = FText::Format(LOCTEXT("InvalidFileNameBody", "{0} is not a valid name for a file."), FText::FromString(FULangConversionUtils::ULangStrToFString(InputName)));
				FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
				return;
			}
			
			const uLang::CUTF8String OldFileDirectory = uLang::FilePathUtils::GetDirectory(OldFilePath);
			const uLang::CUTF8String NewFilePath = uLang::FilePathUtils::CombinePaths(OldFileDirectory, NewEntryName);
			if (OldFilePath == NewFilePath)
			{
				// Same name detected, do nothing.
				return;
			}

#if VISUAL_VERSE_ENABLE_SOURCE_CONTROL
			if (ISourceControlModule::Get().IsEnabled())
			{
				if (CheckForCaseOnlyRename(OldFilePath, NewFilePath))
				{
					return;
				}
			}
#endif

			SourceControlHelper->RenameFile(OldFilePath, NewFilePath);
		}
	}
}

ECheckBoxState SCodeOutlinerWidget::FilterCheckBoxState() const
{
	return EnumHasAnyFlags(ViewFilters, EViewFilters::HideEmptyDirectories) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SCodeOutlinerWidget::OnFilterCheckboxStateChange(const ECheckBoxState NewState) 
{
	if (NewState == ECheckBoxState::Checked)
	{
		EnumAddFlags(ViewFilters, EViewFilters::HideEmptyDirectories);
	}
	else
	{
		EnumRemoveFlags(ViewFilters, EViewFilters::HideEmptyDirectories);
	}

	if (SourceDirectories.Num() > 0)
	{
		RefreshDirectoryTreeSource(SourceDirectories[0]->Path);
	}

	RebuildTree();
}

void SCodeOutlinerWidget::UpdateProjectName(const Verse::Vst::TNodePtr<Verse::Vst::Project>& InProjectVst)
{
	if (InProjectVst.IsValid())
	{
		const uLang::CUTF8String ProjectFile = uLang::FilePathUtils::GetFileName(InProjectVst->_FilePath);
		uLang::CUTF8StringView InProjectName;
		uLang::CUTF8StringView InProjectExtension;
		uLang::FilePathUtils::SplitFileName(ProjectFile, InProjectName, InProjectExtension);
		ProjectName = InProjectName;
	}
}

/* IVstTreeView
 ******************************************************************************/

TSharedRef<ICodeOutliner> CreateNewCodeOutlinerWidget(const TSharedPtr<Verse::CVplModel>& VplModel, const Verse::Vst::TNodePtr<Verse::Vst::Project>& ProjectVst, const TSharedRef<FVersaTileSourceControlHelpers>& InSourceControlHelper, FOnVerseExplorerSelected OnSelected, FOnVstNodeRequested InOnVstNodeRequested, const ECodeOutlinerViewType InView)
{
	return SNew(SCodeOutlinerWidget, VplModel, ProjectVst, InSourceControlHelper, OnSelected, InOnVstNodeRequested).AddMetaData(FDriverMetaData::Id(IVersaTilesIde::VisualVerseCodeOutlinerName)).InView(InView);
}

#undef LOCTEXT_NAMESPACE
