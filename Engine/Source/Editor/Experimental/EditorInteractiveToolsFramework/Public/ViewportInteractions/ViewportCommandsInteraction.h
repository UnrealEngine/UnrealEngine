// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"
#include "ViewportCommandsInteraction.generated.h"

class FUICommandInfo;
class FUICommandList;
class UKeyInputBehavior;

/**
 * A viewport interaction class used to add support for a list of FUICommandInfo Commands to the current viewport
 */
UCLASS()
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportCommandsInteraction : public UViewportInteraction, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportCommandsInteraction();

	/**
	 * Sets which commands will be handled by this Command Interaction
	 */
	void SetCommands(const TSharedPtr<FUICommandList>& InEditorCommandList, const TArray<TSharedPtr<FUICommandInfo>>& InCommands);

	// ~ Begin IKeyInputBehaviorTarget
	virtual void OnKeyPressed(const FKey& InKeyID) override;
	virtual void OnKeyReleased(const FKey& InKeyID) override;
	// ~ End IKeyInputBehaviorTarget

	/** Set to true to execute commands on Press instead of Release */
	bool bExecuteOnPress = false;

protected:
	// ~ Begin UViewportInteractionBase
	virtual void OnCommandChordChanged() override;
	virtual TArray<TSharedPtr<FUICommandInfo>> GetCommands() const override;
	// ~ End UViewportInteractionBase

private:
	TArray<FKey> GetKeys();

	void ExecuteCommand(const FKey& InKeyID);
	bool MatchesCommandKey(const TSharedPtr<FUICommandInfo>& InCommandInfo, const FKey& InKeyID) const;

	bool CanBeActivated() const;

	TSharedPtr<FUICommandList> EditorCommandList;
	TArray<TSharedPtr<FUICommandInfo>> Commands;

	TWeakObjectPtr<UKeyInputBehavior> KeyInputBehaviorWeak;
};
