// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class ITableRow;
class SAvaRundownPageRemoteControlProps;
class STableViewBase;
class SWidget;
struct FRemoteControlEntity;

class FAvaRundownRCFieldItem : public TSharedFromThis<FAvaRundownRCFieldItem>
{
public:
	static TSharedPtr<FAvaRundownRCFieldItem> CreateItem(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel
		, const TSharedRef<FRemoteControlEntity>& InEntity
		, bool bInControlled);

	virtual ~FAvaRundownRCFieldItem() = default;

	TSharedPtr<FRemoteControlEntity> GetEntity() const
	{
		return EntityOwnerWeak.Pin();
	}

	bool IsEntityControlled() const
	{
		return bEntityControlled;
	}

	TConstArrayView<TSharedPtr<FAvaRundownRCFieldItem>> GetChildren() const
	{
		return Children;
	}

	TSharedRef<ITableRow> CreateWidget(const TSharedRef<SAvaRundownPageRemoteControlProps>& InPropertyPanel, const TSharedRef<STableViewBase>& InOwnerTable);

	virtual TSharedPtr<SWidget> GetNameWidget() const;

	virtual TSharedPtr<SWidget> GetValueWidget() const = 0;

protected:
	TWeakPtr<FRemoteControlEntity> EntityOwnerWeak;

	bool bEntityControlled = false;

	TArray<TSharedPtr<FAvaRundownRCFieldItem>> Children;
};
