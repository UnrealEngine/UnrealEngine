// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomNodeBuilder.h"
#include "Types/SlateEnums.h"

class FDetailWidgetRow;
class IDetailChildrenBuilder;

namespace UE::PropertyInterface::Private
{

//Represents single structure (List of fields)
class FPropertyInterfaceLayout : public IDetailCustomNodeBuilder, public TSharedFromThis<FPropertyInterfaceLayout>
{
public:
	FPropertyInterfaceLayout(TWeakPtr<class FPropertyInterfaceDetails> InPropertyInterfaceDetails);

	void OnChanged();

	FText OnGetDocumentationText() const;
	void OnDocumentationCommitted(const FText& NewText, ETextCommit::Type InTextCommit);

	/** IDetailCustomNodeBuilder Interface*/
	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren) override;
	virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override;

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override {}

	virtual FName GetName() const override;
	virtual bool InitiallyCollapsed() const override { return false; }

private:
	TWeakPtr<class FPropertyInterfaceDetails> PropertyInterfaceDetails;
	FSimpleDelegate OnRegenerateChildren;
};

}