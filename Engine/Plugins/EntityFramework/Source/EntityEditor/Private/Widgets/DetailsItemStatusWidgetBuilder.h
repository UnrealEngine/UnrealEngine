//  Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Overrides/PropertyStateChangeMonitor.h"
#include "Widgets/Input/SComboButton.h"
#include "Templates/SharedPointerFwd.h"
#include "UserInterface/Widgets/PropertyUpdatedWidgetBuilder.h"

class SDetailsItemStatusWidget;
struct FDetailsItemStatusWidgetStyle;
class FPropertyPath;
class FPropertyStateChangeMonitor;
enum class EOverriddenState : uint8;
class FDetailsDisplayManager;

DECLARE_DELEGATE_OneParam(FGetIsRowHoveredOver, bool)

/**
 * A Display builder for the overrides combo button 
 */
class FDetailsItemStatusWidgetBuilder : public FPropertyUpdatedWidgetBuilder
{
public:
	DECLARE_DELEGATE_RetVal(TSharedRef<SWidget>, FOnGetWidget);

public:

	/**
	 * the delegate to get the menu content
	 */
	FOnGetContent OnGetContent;

	/**
	 * The constructor, which takes a @code TSharedRef<FDetailsDisplayManager> @endcode to initialize
	 * the Details Display Manager
	 *
	 * @param InDetailsDisplayManager the FDetailsDisplayManager which manages the details display
	 * than a property row   
	 */
	FDetailsItemStatusWidgetBuilder(
		const TSharedRef<FDetailsDisplayManager>& InDetailsDisplayManager,
		const TWeakObjectPtr<UObject>& InObject,
		FPropertyStateChangeMonitor& InPropertyStateChangeWatcher);

	/**
	 * Set the OnGetContent for the menu that this button is responsible for
	 */
	FDetailsItemStatusWidgetBuilder& Set_OnGetContent(FOnGetContent InOnGetContent);

	/**
	 * Sets a delegate for creating additional external status widgets which are placed to the right of the default status widget.
	 */
	FDetailsItemStatusWidgetBuilder& Set_OnGetAdditionalStatusWidgets(FOnGetWidget InOnGetAdditionalStatusWidgets);

	void SetPropertyPath(const TSharedRef<FPropertyPath>& InPropertyPath);

	/**
	 * Implements the generation of the Category Menu button SWidget
	 */
	virtual TSharedPtr<SWidget> GenerateWidget() override;

	/**
	 * Converts this into the SWidget it builds
	 */
	virtual ~FDetailsItemStatusWidgetBuilder() override;

	/**
	 * Converts this into the SWidget it builds
	 */
	TSharedRef<SWidget> operator*();

private:

	/**
	 * The @code DetailsDisplayManager @endcode which provides an API to manage some of the characteristics of the
	 * details display
	 */
	TSharedRef<FDetailsDisplayManager> DisplayManager;

	/**
	 * The UObject that will be queried for its override state
	 */
	TWeakObjectPtr<UObject> Object;

	TSharedPtr<FPropertyPath> PropertyPath;
	
	FPropertyStateChangeMonitor& Watcher;

	FOnGetWidget OnGetAdditionalStatusWidgets;

	/**
	 * if true this is a builder for an Overrides combo button for a Category, else it is a builder
	 * for Properties within a Category 
	 */
	bool bIsCategory = true;

};

namespace DetailsItemStatusWidget::Private
{
	const FDetailsItemStatusWidgetStyle* GetDefaultStyle();
	const FDetailsItemStatusWidgetStyle* MatchObjectState(const FPropertyStateChangeMonitor::FWatchToken& Token);
	const FDetailsItemStatusWidgetStyle* MatchPropertyState(const FPropertyStateChangeMonitor::FWatchToken& Token);
}