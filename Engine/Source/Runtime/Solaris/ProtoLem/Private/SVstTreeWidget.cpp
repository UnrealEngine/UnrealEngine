// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SVstTreeWidget.h"
#include "VplModel.h"
#include "Widgets/Views/STreeView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Framework/Views/TableViewTypeTraits.h"
#include "IVplIde.h" // for IVplDataSource
#include "VplSharedTypes.h" // for TSRefMapKeyFuncs

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Syntax/VstNode.h" // for Vst::Node, GeneratePathToNode()
#include "ULangUEUtils.h"
#include "TSRefTypeTraits.h"

#define LOCTEXT_NAMESPACE "ProtoLem"

/* VstTreeWidget_Impl
 ******************************************************************************/

using FVstTreeItemType = Verse::Vst::TNodeRef<Verse::Vst::Node>;

namespace VstTreeWidget_Impl
{
	static auto MakeWidgetForNode(const FVstTreeItemType& InNode, const TSharedPtr<Verse::CVplModel>& VplModel)->TSharedRef<SWidget>;
}

static uint32 GetTypeHash(const FVstTreeItemType& InSRef)
{
	return ::PointerHash(InSRef.Get());
}

static FText AsFText(const Verse::SLocus& Whence)
{
	const bool bIsValid = Whence.IsValid();

	return bIsValid
		? FText::Format(NSLOCTEXT("SolDev", "Whence", "[{0},{1}]"), FText::AsNumber(Whence.BeginRow()), FText::AsNumber(Whence.EndRow()))
		: NSLOCTEXT("SolDev", "InvalidWhence", "[?,?]");
}

FText VstTreeWidget_Impl::DecodeTag(const Verse::Vst::Node& Node)
{
	using NodeType = Verse::Vst::NodeType;
	switch (Node.GetParent() ? Node.GetParent()->GetElementType() : Verse::Vst::NodeType::Clause)
	{
	case NodeType::PrePostCall:
	{
		using Op = Verse::Vst::PrePostCall::Op;
		switch (Node.GetTag<Op>())
		{
		case Op::Expression:     return NSLOCTEXT("SolDev", "xpr", "xpr");
		case Op::Option:    return NSLOCTEXT("SolDev", " ? ", " ? ");
		case Op::Pointer:      return NSLOCTEXT("SolDev", " ^ ", " ^ ");
		case Op::DotIdentifier: return NSLOCTEXT("SolDev", ".id", ".id");
		case Op::SureCall: return NSLOCTEXT("SolDev", "( )", "( )");
		case Op::FailCall: return NSLOCTEXT("SolDev", "[ ]", "[ ]");
		default: return FText::AsNumber(Node.GetTag<uint8_t>());
		}
	}
	case NodeType::BinaryOpAddSub:
	{
		using Op = Verse::Vst::BinaryOp::op;
		if (Node.GetElementType() == Verse::Vst::NodeType::Operator)
		{
			const uLang::CUTF8String& OpString = Node.As<Verse::Vst::Operator>().GetSourceText();
			if (OpString.ByteLen() == 1)
			{
				if (OpString[0] == u'+')
				{
					return NSLOCTEXT("SolDev", "+", "+");
				}
				else
				{
					return NSLOCTEXT("SolDev", "-", "-");
				}
			}
		}
		return FText::AsNumber(Node.GetTag<uint8_t>());
	}
	case NodeType::BinaryOpMulDivInfix:
	{
		using Op = Verse::Vst::BinaryOp::op;
		if (Node.GetElementType() == Verse::Vst::NodeType::Operator)
		{
			const uLang::CUTF8String& OpString = Node.As<Verse::Vst::Operator>().GetSourceText();
			if (OpString.ByteLen() == 1)
			{
				if (OpString[0] == u'*')
				{
					return NSLOCTEXT("SolDev", "*", "*");
				}
				else
				{
					return NSLOCTEXT("SolDev", "/", "/");
				}
			}
		}
		return FText::AsNumber(Node.GetTag<uint8_t>());
	}
	case NodeType::BinaryOpRange:
	{
		return NSLOCTEXT("SolDev", "..", "..");
	}
	case NodeType::BinaryOpArrow:
	{
		return NSLOCTEXT("SolDev", "->", "->");
	}
	case NodeType::FlowIf:
	{
		using Op = Verse::Vst::FlowIf::ClauseTag;
		switch (Node.GetTag<Op>())
		{
		case Op::condition:    return NSLOCTEXT("SolDev", "if", "if"); 
		case Op::then_body:    return NSLOCTEXT("SolDev", "then", "then"); 
		case Op::else_body:    return NSLOCTEXT("SolDev", "else", "else"); 
		default: return FText::AsNumber(Node.GetTag<uint8_t>());
		}
	}
	default:
		return FText::AsNumber(Node.GetTag<uint8_t>());
	}
}

static auto VstTreeWidget_Impl::MakeWidgetForNode(const FVstTreeItemType& InNode, const TSharedPtr<Verse::CVplModel>& VplModel)->TSharedRef<SWidget>
{
	using namespace Verse;

	TSharedPtr<SWidget> Content;

	const uint8_t NodeTag = InNode->GetTag<uint8_t>();

	switch (InNode->GetElementType())
	{
	case Vst::NodeType::Identifier:
	{
		const Vst::Identifier& InIdentifierNode = InNode->As<Verse::Vst::Identifier>();
		const FString IdentifierName = FULangConversionUtils::ULangStrToFString(InIdentifierNode.GetSourceText());
		Content =
			SNew(STextBlock)
				.Text(FText::FromString(IdentifierName));
	}
	break;

	case Vst::NodeType::Operator:
	{
		const Vst::Operator& OperatorNode = *static_cast<Vst::Operator*>(InNode.Get());
		Content =
			SNew(STextBlock)
			.Text(FText::FromString(FString::Format(TEXT("'{0}'"), { FULangConversionUtils::ULangStrToFString(OperatorNode.GetSourceText()) })));
	}
	break;

	case Vst::NodeType::IntLiteral:
	{
		Content = SNew(STextBlock)
					  .Text(FText::FromString(
						  FULangConversionUtils::ULangStrToFString(InNode->As<Verse::Vst::IntLiteral>().GetStringValue())));
	}
	break;
	case Vst::NodeType::CharLiteral:
	{
		const Vst::CharLiteral& CharLiteralNode = *static_cast<Vst::CharLiteral*>(InNode.Get());
		Content =
			SNew(STextBlock)
			.Text(FText::FromString(FString::Format(TEXT("'{0}'"), { FULangConversionUtils::ULangStrToFString(CharLiteralNode.ToString()) })));
	}
	break;
	case Vst::NodeType::StringLiteral:
	{
		Content =
			SNew(STextBlock)
			.Text(FText::FromString(FString::Format(TEXT("\"{0}\""), { FULangConversionUtils::ULangStrToFString(InNode->As<Verse::Vst::StringLiteral>().GetSourceText()) })));
	}
	break;
	case Vst::NodeType::PathLiteral:
	{
		const Vst::PathLiteral& InPathNode = static_cast<Vst::PathLiteral&>(*InNode);
		Content =
			SNew(STextBlock)
			.Text(FText::FromString(FULangConversionUtils::ULangStrToFString(InPathNode.GetSourceText())));
	}
	break;

	case Vst::NodeType::Comment:
	{
		const Vst::TNodeRef<Vst::Comment>& InCommentNode = InNode.As<Vst::Comment>();
		Content =
			SNew(STextBlock)
			.Text(FText::FromString((FULangConversionUtils::ULangStrToFString(InCommentNode->GetSourceText()))));
	}
	
	break;

	default:
	{
		const FString NodeName(UTF8_TO_TCHAR(InNode->GetElementName()));
		Content = SNew(STextBlock)
			.Text(FText::FromString(FString::Format(TEXT("[ {0} ]"), { NodeName })));
	}
	break;
	};

	return
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		[
			Content.ToSharedRef()
		]
		+SHorizontalBox::Slot()
		.VAlign(VAlign_Center)
		.AutoWidth()
		[
			SNew(STextBlock)
			.Text(AsFText(InNode->Whence()))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(5,0,5,0))
		[
			SNew(STextBlock).Text(FText::Format(NSLOCTEXT("SolDev", "Tag", "{0} {1}"), VstTreeWidget_Impl::DecodeTag(*InNode.Get()), InNode->GetMappedAstNode() ? FText::FromString(TEXT("AST")) : FText::FromString((TEXT("...")))))
		];
}

/* SVstTreeWidget
 ******************************************************************************/

class SVstTreeWidget final : public SCompoundWidget, public IVstTreeView
{
public:
	~SVstTreeWidget();

	SLATE_BEGIN_ARGS(SVstTreeWidget)
	{}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, const TSharedRef<Verse::CVplModel>& InVplModel);

	//~ Begin IVstTreeView interface
	virtual void RefreshTreeSource(const Verse::Vst::NodeArray& NewTreeSource) override;
	virtual void RefreshModelAndTreeSource(const TSharedRef<Verse::CVplModel>& InModel) override;
	virtual TSharedRef<SWidget> AsWidget() override { return SharedThis(this); }
	//~ End IVstTreeView interface

private:
	void ModelViewSetup();
	void OnVstStructureChange(const Verse::CStructureChangedEvent& e, bool bShouldAnimate);
	void OnDataSourceChanged();
	void OnTreeSelectionChanged(Verse::Vst::TNodePtr<Verse::Vst::Node> InItem, ESelectInfo::Type SelectionType);

	TSharedPtr<Verse::CVplModel> VplModel;
	TSharedPtr<STreeView<FVstTreeItemType>> TreeViewWidget;
	TArray<FVstTreeItemType> TreeItemsSource;
};

SVstTreeWidget::~SVstTreeWidget()
{
	VplModel->GetDataSource()->OnDataUpdate().RemoveAll(this);
	VplModel->OnStructureChanged().RemoveAll(this);
}

void SVstTreeWidget::Construct(const FArguments& Args, const TSharedRef<Verse::CVplModel>& InVplModel)
{
	VplModel = InVplModel;

	ChildSlot
	[
		SNew(SBorder)
			.Padding(0)
		[
			SAssignNew(TreeViewWidget, STreeView<FVstTreeItemType>)
				.TreeItemsSource(&TreeItemsSource)
				.OnGetChildren_Lambda([](const FVstTreeItemType& InNode, TArray<FVstTreeItemType>& OutChildren)
				{
					if (InNode->GetAux().IsValid())
					{
						OutChildren.Add(InNode->GetAux().AsRef());
					}

					if (InNode->GetPrefixComments().Num() > 0)
					{
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetPrefixComments())
						{
							OutChildren.Add(Child);
						}
					}

					if (InNode->GetPostfixComments().Num() > 0)
					{
						for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetPostfixComments())
						{
							OutChildren.Add(Child);
						}
					}

					for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& Child : InNode->GetChildren())
					{
						OutChildren.Add(Child);
					}
							
				})
				.OnGenerateRow_Lambda([InVplModel](const FVstTreeItemType& InNode, const TSharedRef<STableViewBase>& InOwnerTable )
				{
					return
					SNew(STableRow<FVstTreeItemType>, InOwnerTable)
					.ShowWires(true)
					[
						VstTreeWidget_Impl::MakeWidgetForNode(InNode, InVplModel)
					];
				})
				.OnSelectionChanged_Raw(this, &SVstTreeWidget::OnTreeSelectionChanged)
		]
	];

	ModelViewSetup();
	RefreshTreeSource(VplModel->GetProgramSnippet().GetVst()->GetChildren());
}

void SVstTreeWidget::RefreshModelAndTreeSource(const TSharedRef<Verse::CVplModel>& InModel)
{
	ensure(InModel->GetProgramSnippet().GetVst().IsValid());
	VplModel = InModel;
	ModelViewSetup();
	RefreshTreeSource(VplModel->GetProgramSnippet().GetVst()->GetChildren());
}

void SVstTreeWidget::RefreshTreeSource(const Verse::Vst::NodeArray& NewTreeSource)
{
	TreeItemsSource.Reset(NewTreeSource.Num());
	for (const Verse::Vst::TNodeRef<Verse::Vst::Node>& VstNode : NewTreeSource)
	{
		TreeItemsSource.Add(VstNode);
	}
	TreeViewWidget->SetTreeItemsSource(&TreeItemsSource);
	TreeViewWidget->RequestTreeRefresh();
}

void SVstTreeWidget::ModelViewSetup()
{
	VplModel->OnStructureChanged().AddRaw(this, &SVstTreeWidget::OnVstStructureChange);
	VplModel->GetDataSource()->OnDataUpdate().AddRaw(this, &SVstTreeWidget::OnDataSourceChanged);
}

void SVstTreeWidget::OnVstStructureChange(const Verse::CStructureChangedEvent& e, bool bShouldAnimate)
{
	const Verse::Vst::TNodeRef<Verse::Vst::Snippet>& CurrentVstSnippet = VplModel->GetProgramSnippet().GetVst();

	// for removals, this event is triggered before the node is deleted
	// so we need to exclude it from the tree item's source
	if (e.Action() == Verse::CStructureChangedEvent::EAction::Remove &&
		e.PathToNode().Path.Num() == 1 && 
		CurrentVstSnippet->GetChildren().IsValidIndex(e.PathToNode().Path[0]))
	{
		Verse::Vst::NodeArray NewItemSource = CurrentVstSnippet->GetChildren();
		NewItemSource.RemoveAt(e.PathToNode().Path[0]);

		RefreshTreeSource(NewItemSource);
	}
	else
	{
		RefreshTreeSource(CurrentVstSnippet->GetChildren());
	}	
}

void SVstTreeWidget::OnDataSourceChanged()
{
	TreeViewWidget->RequestTreeRefresh();
}

void SVstTreeWidget::OnTreeSelectionChanged(Verse::Vst::TNodePtr<Verse::Vst::Node> /*InItem*/, ESelectInfo::Type SelectionType)
{
	TArray<FVstTreeItemType> SelectedNodes = TreeViewWidget->GetSelectedItems();
	if (SelectedNodes.Num() > 0)
	{
		VplModel->OnVstHighlighted().Broadcast(SelectedNodes[0], SelectedNodes.Last());
	}
	else
	{
		Verse::Vst::TNodePtr<Verse::Vst::Node> NullNode;
		VplModel->OnVstHighlighted().Broadcast(NullNode, NullNode);
	}
}

/* IVstTreeView
 ******************************************************************************/

TSharedRef<IVstTreeView> CreateNewVstTreeWidget(const TSharedRef<Verse::CVplModel>& VplModel)
{
	return SNew(SVstTreeWidget, VplModel);
}

#undef LOCTEXT_NAMESPACE
