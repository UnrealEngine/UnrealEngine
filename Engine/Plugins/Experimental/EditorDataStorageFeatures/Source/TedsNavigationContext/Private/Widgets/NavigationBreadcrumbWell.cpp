// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationBreadcrumbWell.h"

#include "NavigationBreadcrumb.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextController.h"
#include "TedsNavigationContextStyle.h"


namespace UE::Editor::DataStorage::NavigationContext
{

SBreadcrumbWell::SBreadcrumbWell()
	: Breadcrumbs(this)
{
}

SBreadcrumbWell::~SBreadcrumbWell()
{
	if (DataStorage && DataStorage->IsRowAvailable(HistoryRow))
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
		if (DataStorage && DataStorage->IsRowAvailable(HistoryRow))
		{
			return DataStorage->GetColumn<FNavigationHistoryColumn>(HistoryRow);
		}
		return nullptr;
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
	const FNavigationViewScopeColumn* CurrentViewScope = (DataStorage && DataStorage->IsRowAvailable(CurrentViewScopeRow))
		? DataStorage->GetColumn<FNavigationViewScopeColumn>(CurrentViewScopeRow)
		: nullptr;

	if (!CurrentViewScope)
	{
		Breadcrumbs.Empty();
		return;
	}

	auto MakeBreadcrumb = [this](RowHandle LocationRow)
	{
		const RowHandle ViewRow = GetViewRelationshipRowForLocation(DataStorage, HistoryRow, LocationRow);

		FPathInfo PathInfo;
		if (FNavigationPathColumn* PathColumn = DataStorage->GetColumn<FNavigationPathColumn>(LocationRow))
		{
			PathInfo.FullPath = PathColumn->FullPath;
			PathInfo.PathSegments = PathColumn->PathSegments;
		}

		return SNew(SBreadcrumb)
			.Style(Style)
			.DataStorage(DataStorage)
			.NavigationContextRow(HistoryRow)
			.LocationRow(LocationRow)
			.ViewRow(ViewRow)
			.PathInfo(PathInfo);
	};

	// Trim any breadcrumb widgets beyond the current path length.
	while (Breadcrumbs.Num() > CurrentViewScope->Locations.Num())
	{
		Breadcrumbs.RemoveAt(Breadcrumbs.Num() - 1);
	}

	// This is dirt simple and could be improved to reduce recreation.
	// Having the previous/next data is pretty important for layout, which complicates things.
	// Reuse the persistent SBreadcrumb widget for a slot whenever its location still matches; only
	// build a fresh widget when the location changed or the slot didn't exist yet.
	for (int32 Index = 0; Index < CurrentViewScope->Locations.Num(); ++Index)
	{
		const RowHandle LocationRow = CurrentViewScope->Locations[Index];

		if (Index < Breadcrumbs.Num())
		{
			if (Breadcrumbs[Index]->GetLocationRow() != LocationRow)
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
		const bool bIsSelected = Item->GetLocationRow() == CurrentViewScope->CurrentLocation;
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

		const FVector2D ChildDesiredSize = Child->GetDesiredSize();
		ArrangedChildren.AddWidget(ChildVisibility,
			AllottedGeometry.MakeChild(Child, FVector2D(XOffset, 0.0f), FVector2D(ChildDesiredSize.X, Height)));

		XOffset += static_cast<float>(ChildDesiredSize.X);
	}
}

FVector2D SBreadcrumbWell::ComputeDesiredSize(float) const
{
	FVector2D Size(0.0f, 0.0f);

	for (int32 Index = 0; Index < Breadcrumbs.Num(); ++Index)
	{
		const FVector2D ChildDesiredSize = Breadcrumbs[Index]->GetDesiredSize();
		Size.X += ChildDesiredSize.X;
		Size.Y = FMath::Max(Size.Y, ChildDesiredSize.Y);
	}

	return Size;
}

FChildren* SBreadcrumbWell::GetChildren()
{
	return &Breadcrumbs;
}

}
