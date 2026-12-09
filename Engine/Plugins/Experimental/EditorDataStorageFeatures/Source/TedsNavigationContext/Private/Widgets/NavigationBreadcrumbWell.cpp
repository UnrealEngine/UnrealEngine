// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationBreadcrumbWell.h"

#include "NavigationBreadcrumb.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextController.h"
#include "TedsNavigationContextStyle.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"


namespace UE::Editor::DataStorage::NavigationContext
{

namespace BreadcrumbWellPrivate
{
	constexpr float SubScopeUnderlineThickness = 2.0f;
}

SBreadcrumbWell::SBreadcrumbWell()
	: Breadcrumbs(this)
{
}

SBreadcrumbWell::~SBreadcrumbWell()
{
	if (DataStorage)
	{
		if (FOnNavigationRowChangedColumn* OnChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(HistoryRow))
		{
			OnChangedColumn->OnRowChanged->RemoveAll(this);
		}
	}
}

void SBreadcrumbWell::Construct(const FArguments& InArgs, ICoreProvider* InDataStorage)
{
	HistoryRow = InArgs._Row;
	DataStorage = InDataStorage;

	// Fall back to the module's navigation bar style when the caller doesn't override it, so an
	// owner can instance this well with nothing more than the row and the data storage.
	Style = InArgs._Style ? InArgs._Style : &FTedsNavigationContextStyle::GetNavigationBarStyle();
	OnSelectedBreadcrumbChanged = InArgs._OnSelectedBreadcrumbChanged;

	if (DataStorage && DataStorage->IsRowAvailable(HistoryRow))
	{
		if (FOnNavigationRowChangedColumn* OnChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(HistoryRow))
		{
			OnChangedColumn->OnRowChanged->AddSP(this, &SBreadcrumbWell::OnChanged);
		}
		
		OnChanged(HistoryRow);
	}
}

void SBreadcrumbWell::OnChanged(RowHandle ChangedHandle)
{
	// This should be a signal or something similar
	const FNavigationHistoryColumn* History = [this]() -> const FNavigationHistoryColumn*
	{
		return DataStorage ? DataStorage->GetColumn<FNavigationHistoryColumn>(HistoryRow) : nullptr;
	}();

	RowHandle NewCurrentViewScopeRow = History ? History->Current : InvalidRowHandle;
	if (NewCurrentViewScopeRow != CurrentViewScopeRow)
	{
		CurrentViewScopeRow = NewCurrentViewScopeRow;
		UpdateBreadcrumbs();
	}
}

void SBreadcrumbWell::UpdateBreadcrumbs()
{
	const FNavigationViewScopeColumn* CurrentViewScope = DataStorage
		? DataStorage->GetColumn<FNavigationViewScopeColumn>(CurrentViewScopeRow)
		: nullptr;

	// The sub-scope can change without any breadcrumb changing.
	Invalidate(EInvalidateWidgetReason::Paint);
	SubScopes.Reset();
	ActiveSubScope = INDEX_NONE;

	if (!CurrentViewScope)
	{
		Breadcrumbs.Empty();
		return;
	}

	if (const FNavigationSubScopeColumn* SubScope = DataStorage->GetColumn<FNavigationSubScopeColumn>(CurrentViewScopeRow))
	{
		FNavigationSubScopeColumn Normalized = *SubScope;
		Normalized.Normalize(CurrentViewScope->Targets.Num());
		ActiveSubScope = Normalized.FindItemContaining(CurrentViewScope->Targets.Find(CurrentViewScope->CurrentTarget));
		SubScopes = MoveTemp(Normalized.Items);
	}

	auto MakeBreadcrumb = [this](RowHandle TargetRow)
	{
		const RowHandle ViewRow = GetViewRelationshipRowForTarget(DataStorage, HistoryRow, TargetRow);

		FPathInfo PathInfo;
		if (FNavigationPathColumn* PathColumn = DataStorage->GetColumn<FNavigationPathColumn>(TargetRow))
		{
			PathInfo.FullPath = PathColumn->FullPath;
			PathInfo.PathSegments = PathColumn->PathSegments;
		}

		return SNew(SBreadcrumb)
			.Style(Style)
			.DataStorage(DataStorage)
			.NavigationContextRow(HistoryRow)
			.TargetRow(TargetRow)
			.ViewRow(ViewRow)
			.PathInfo(PathInfo);
	};

	// Trim any breadcrumb widgets beyond the current path length.
	while (Breadcrumbs.Num() > CurrentViewScope->Targets.Num())
	{
		Breadcrumbs.RemoveAt(Breadcrumbs.Num() - 1);
	}

	// This is dirt simple and could be improved to reduce recreation.
	// Having the previous/next data is pretty important for layout, which complicates things.
	// Reuse the persistent SBreadcrumb widget for a slot whenever its location still matches; only
	// build a fresh widget when the location changed or the slot didn't exist yet.
	for (int32 Index = 0; Index < CurrentViewScope->Targets.Num(); ++Index)
	{
		const RowHandle LocationRow = CurrentViewScope->Targets[Index];

		if (Index < Breadcrumbs.Num())
		{
			if (Breadcrumbs[Index]->GetTargetRow() != LocationRow)
			{
				// Replace via the managed mutators so parent-widget attachment and ChildOrder
				// invalidation are handled (direct operator[] assignment would bypass both).
				Breadcrumbs.RemoveAt(Index);
				Breadcrumbs.Insert(MakeBreadcrumb(LocationRow), Index);
			}
		}
		else
		{
			Breadcrumbs.Add(MakeBreadcrumb(LocationRow));
		}
	}

	auto GetBreadcrumbSafe = [this](int32 Index) -> TSharedPtr<SBreadcrumb>
	{
		if (Index >= 0 && Index < Breadcrumbs.Num())
		{
			return Breadcrumbs[Index];
		}
		return nullptr;
	};

	// Refresh selection and neighbor context on each breadcrumb. SetContext updates each widget's
	// own separator/path display in place when its relationship to a neighbor changes.
	for (int32 Index = 0; Index < Breadcrumbs.Num(); ++Index)
	{
		const TSharedRef<SBreadcrumb>& Item = Breadcrumbs[Index];
		const bool bIsSelected = Item->GetTargetRow() == CurrentViewScope->CurrentTarget;
		Item->SetIsSelected(bIsSelected);
		Item->SetContext(GetBreadcrumbSafe(Index - 1), GetBreadcrumbSafe(Index + 1));

		if (bIsSelected)
		{
			OnSelectedBreadcrumbChanged.ExecuteIfBound(Item.ToSharedPtr());
		}
	}
}

void SBreadcrumbWell::OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const
{
	// Breadcrumbs have variable (auto) widths; arrange them left to right at their desired width,
	// filling the well's height. No overlap, so the base SPanel::OnPaint order is sufficient.
	const float Height = AllottedGeometry.GetLocalSize().Y;
	float XOffset = 0.0f;

	for (int32 Index = 0; Index < Breadcrumbs.Num(); ++Index)
	{
		const TSharedRef<SBreadcrumb>& Child = Breadcrumbs[Index];

		const EVisibility ChildVisibility = Child->GetVisibility();
		if (!ArrangedChildren.Accepts(ChildVisibility))
		{
			continue;
		}

		const FVector2f ChildDesiredSize = Child->GetDesiredSize();
		ArrangedChildren.AddWidget(ChildVisibility,
			AllottedGeometry.MakeChild(Child, FVector2f(XOffset, 0.0f), FVector2f(ChildDesiredSize.X, Height)));

		XOffset += static_cast<float>(ChildDesiredSize.X);
	}
}

FVector2D SBreadcrumbWell::ComputeDesiredSize(float) const
{
	FVector2D Size(0.0f, 0.0f);

	for (int32 Index = 0; Index < Breadcrumbs.Num(); ++Index)
	{
		const FVector2f ChildDesiredSize = Breadcrumbs[Index]->GetDesiredSize();
		Size.X += ChildDesiredSize.X;
		Size.Y = FMath::Max(Size.Y, ChildDesiredSize.Y);
	}

	return Size;
}

FChildren* SBreadcrumbWell::GetChildren()
{
	return &Breadcrumbs;
}

int32 SBreadcrumbWell::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace BreadcrumbWellPrivate;

	int32 MaxLayerId = SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);

	if (SubScopes.IsEmpty())
	{
		return MaxLayerId;
	}

	// The left edge of each breadcrumb, with a final entry for the right edge of the last one.
	TArray<float, TInlineAllocator<8>> Edges;
	Edges.Reserve(Breadcrumbs.Num() + 1);
	float XOffset = 0.0f;
	Edges.Add(XOffset);
	for (int32 Index = 0; Index < Breadcrumbs.Num(); ++Index)
	{
		const TSharedRef<SBreadcrumb>& Child = Breadcrumbs[Index];
		if (Child->GetVisibility() != EVisibility::Collapsed)
		{
			XOffset += static_cast<float>(Child->GetDesiredSize().X);
		}
		Edges.Add(XOffset);
	}

	const float Height = AllottedGeometry.GetLocalSize().Y;
	const float Thickness = FMath::Min(SubScopeUnderlineThickness, Height);

	// Draw an underline for each sub-scope
	++MaxLayerId;
	for (int32 SubScopeIndex = 0; SubScopeIndex < SubScopes.Num(); ++SubScopeIndex)
	{
		const FNavigationSubScopeItem& SubScope = SubScopes[SubScopeIndex];
		if (SubScope.Start < 0 || SubScope.End >= Breadcrumbs.Num())
		{
			continue;
		}

		const float UnderlineLeft = Edges[SubScope.Start];
		const float UnderlineRight = Edges[SubScope.End + 1];
		if (UnderlineRight <= UnderlineLeft)
		{
			continue;
		}

		const FSlateColor& Color = SubScopeIndex == ActiveSubScope ? Style->ActiveSubScopeColor : Style->SubScopeColor;
		FSlateDrawElement::MakeBox(
			OutDrawElements,
			MaxLayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(UnderlineRight - UnderlineLeft, Thickness), FSlateLayoutTransform(FVector2f(UnderlineLeft, Height - Thickness))),
			FAppStyle::GetBrush(TEXT("WhiteBrush")),
			ESlateDrawEffect::None,
			InWidgetStyle.GetColorAndOpacityTint() * Color.GetColor(InWidgetStyle));
	}

	return MaxLayerId;
}

}
