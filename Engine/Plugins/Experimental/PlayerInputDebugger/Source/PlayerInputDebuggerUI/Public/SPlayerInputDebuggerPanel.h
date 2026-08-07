// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Docking/TabManager.h"
#include "IMessageContext.h"
#include "InputDebugUIExtensions.h"
#include "PlayerInputDebuggerMessages.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SCompoundWidget.h"

class FInputDebugInstanceDiscovery;
class IInputDebugSession;
class SDockTab;
class SEditableTextBox;
class SEnhancedInputTab;
class SGlobalInputInfoSection;
class SInputDevicesTab;
class SInputReplayTab;
class SPlayerInputEventsTab;

/**
 * Root widget of the Player Input Debugger.
 *
 * Hosted both by the editor's nomad tab and by the standalone
 * PlayerInputDebugger program. Owns instance discovery and the active
 * IInputDebugSession: a connection bar lists every reachable instance (this
 * process, other editors, cooked clients) and the rest of the panel — player
 * controller selector, global info section and four dockable sub-tabs —
 * renders whatever the attached session streams in.
 */
class SPlayerInputDebuggerPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPlayerInputDebuggerPanel)
		: _bAutoConnectToLocalInstance(true)
	{}
		// The dock tab that hosts this widget. Required to create the local tab manager.
		SLATE_ARGUMENT(TSharedPtr<SDockTab>, ParentTab)
		// Host-environment hooks (asset navigation, layout ini, editor-only widgets).
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
		// Automatically attach to this process's capture service once discovered (editor hosting).
		SLATE_ARGUMENT(bool, bAutoConnectToLocalInstance)
	SLATE_END_ARGS()

	PLAYERINPUTDEBUGGERUI_API void Construct(const FArguments& InArgs);
	// Exported because SNew in the editor/program modules emits a deleting-
	// destructor thunk that links against this out-of-line destructor.
	PLAYERINPUTDEBUGGERUI_API virtual ~SPlayerInputDebuggerPanel() override;

private:
	// An entry in the instance dropdown, snapshotted from discovery.
	struct FInstanceOption
	{
		FPlayerInputDebuggerServicePong Info;
		FMessageAddress ServiceAddress;
		FText DisplayName;
		bool bIsThisProcess = false;
	};

	TSharedRef<SWidget> MakeConnectionBar();
	TSharedRef<SWidget> MakeConsoleBar();
	void SubmitConsoleCommand();
	void RegisterSubTabs(const TSharedPtr<SDockTab>& ParentTab);
	void OnParentTabClosed(TSharedRef<SDockTab> ClosedTab);

	// Connection handling
	void OnDiscoveredInstancesChanged();
	void ConnectToInstance(const FInstanceOption& Option);
	void DisconnectSession();
	void OnSessionStateChanged();
	FText GetConnectionStatusText() const;
	FSlateColor GetConnectionStatusColor() const;
	FText GetCapabilityWarningText() const;
	TSharedRef<SWidget> MakeInstanceComboEntry(TSharedPtr<FInstanceOption> Option);
	void OnInstanceSelected(TSharedPtr<FInstanceOption> Option, ESelectInfo::Type SelectInfo);
	FText GetSelectedInstanceText() const;

	// Static endpoint registration (devices multicast discovery cannot reach)
	TSharedRef<SWidget> MakeAddDeviceMenu();
	void AddDeviceEndpoint(FString HostNameOrAddress);
	void CommitManualEndpoint();

	// Player controller selection
	void OnPlayerControllersChanged();
	TSharedRef<SWidget> MakePCComboEntry(TSharedPtr<FInputDebugPlayerControllerInfo> Entry);
	void OnPCSelected(TSharedPtr<FInputDebugPlayerControllerInfo> Entry, ESelectInfo::Type SelectInfo);
	FText GetSelectedPCText() const;

	FInputDebugUIExtensions Extensions;
	bool bAutoConnectToLocalInstance = true;

	TSharedPtr<FInputDebugInstanceDiscovery> Discovery;
	TSharedPtr<IInputDebugSession> Session;
	FDelegateHandle SessionStateChangedHandle;
	FDelegateHandle SessionPCsChangedHandle;
	FGuid ConnectedInstanceId;

	TArray<TSharedPtr<FInstanceOption>> InstanceOptions;
	TSharedPtr<SComboBox<TSharedPtr<FInstanceOption>>> InstanceCombo;
	TSharedPtr<SEditableTextBox> StaticEndpointInput;

	/**
	 * Port appended when adding a discovered device from the Add Device
	 * dropdown. The game on the device must pin its message bus to the same
	 * port (-UDPMESSAGING_TRANSPORT_UNICAST=0.0.0.0:<port>) because the
	 * default is an unreachable ephemeral port.
	 */
	FString DeviceEndpointPort = TEXT("6667");

	TArray<TSharedPtr<FInputDebugPlayerControllerInfo>> PCEntries;
	TSharedPtr<FInputDebugPlayerControllerInfo> SelectedPC;
	TSharedPtr<SComboBox<TSharedPtr<FInputDebugPlayerControllerInfo>>> PCCombo;

	TSharedPtr<SEditableTextBox> ConsoleInput;

	TSharedPtr<SPlayerInputEventsTab> PlayerInputEventsTab;
	TSharedPtr<SInputDevicesTab> DevicesTab;
	TSharedPtr<SEnhancedInputTab> EnhancedInputTab;
	TSharedPtr<SInputReplayTab> ReplayTab;
	TSharedPtr<SGlobalInputInfoSection> GlobalInfoSection;

	TSharedPtr<FTabManager> TabManager;
	TSharedPtr<FTabManager::FLayout> TabLayout;
};
