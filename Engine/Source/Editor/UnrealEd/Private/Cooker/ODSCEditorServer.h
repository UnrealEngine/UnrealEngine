// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "Cooker/ODSCServer.h"
#include "EditorSubsystem.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include "ODSCEditorServer.generated.h"

class FAssetEditorToolkit;
class UMaterialInterface;
class UPackage;
class UToolMenu;
struct FPropertyChangedEvent;
struct FToolMenuSection;

/**
 * Hosts the on demand shader compilation server inside the editor, so the material being edited is compiled for a cooked
 * client without a separate server process and without saving it first. The material editor and the material instance editor get
 * an ODSC drop down in their toolbars with Connect, Send and Send on Apply. The ODSC.Server console commands do the same
 * without a toolbar, and -EditorODSCServer[=Platform+Platform] starts the server at launch.
 *
 * Sending an edited material tells every connected client to recompile it on demand. Send on Apply does that by itself after an
 * edit that caused a shader recompile, which is an Apply in the material editor and a static permutation change on an instance.
 * A material function is sent as the materials that use it, found in the asset registry because a cooked client keeps no reference
 * to the functions its materials were built from.
 *
 * Requests run on the game thread between frames, so the editor stalls for the duration of each compile request.
 */
UCLASS()
class UODSCEditorServerSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& InCollection) override;
	virtual void Deinitialize() override;

	/**
	 * Warms the global shaders of the platforms, which blocks the editor, and starts listening for clients.
	 * @param InPlatformNames Platforms clients may connect as. Empty uses the platforms from the ODSC.Server.Platforms console variable, then every platform. All also means every platform, each is prepared when its first client connects.
	 * @param InPort Port to listen on, INDEX_NONE for the default.
	 */
	bool StartServer(TArray<FString> const& InPlatformNames, const int32 InPort = INDEX_NONE);

	void StopServer();

	bool IsServerRunning() const;

	bool GetSendOnApply() const
	{
		return bSendOnApply;
	}

	/** Persisted per project. */
	void SetSendOnApply(const bool bInSendOnApply);

	/**
	 * Tells every connected client that the materials at these object paths changed.
	 * @return How many clients were told.
	 */
	int32 SendMaterials(TConstArrayView<FString> InObjectPaths);

	/**
	 * Tells every connected client to run a RecompileShaders command, one of Global, Changed or All.
	 * @return How many clients were told.
	 */
	int32 SendShaderCommand(FString const& InCommand);

	/**
	 * The ODSC.Server.Send command, which follows RecompileShaders: Global, Changed and All make the clients run that command, and
	 * any other argument is a material or material function asset name or object path that the clients recompile together with
	 * the instances that depend on it.
	 */
	void SendFromConsole(TArray<FString> const& InArgs);

	/** Logs whether the server runs, where, for which platforms, and how many clients are connected. */
	void LogStatus() const;

private:
	bool TickServer(float InDeltaTime);
	void ToggleServer();
	void RegisterToolbars();
	void AddToolbarEntry(FToolMenuSection& InSection);
	void FillToolbarMenu(UToolMenu* InMenu);
	void StartFromCommandLine();

	/** Applies pending changes of a material editor, then sends the edited materials of the toolkit. */
	void SendEditedMaterials(TWeakPtr<FAssetEditorToolkit> InToolkit);

	/** Runs the Apply command of a material editor when it has pending changes. The material editor edits a copy and writes it to the asset on Apply. */
	void ApplyPendingChanges(TSharedPtr<FAssetEditorToolkit> InToolkit);

	/** Sends the materials and remembers their shader map hash, so the automatic path does not send them again. */
	int32 SendAndRecord(TArray<FString> const& InObjectPaths);

	/** Remembers the shader map hash of a material that was sent, and drops it from the edits waiting to be judged. */
	void RecordSent(FString const& InObjectPath);

	/** True when the asset's shader map changed since it was last judged, or it was never seen. Remembers the new hash. */
	bool JudgeAsset(const FName InObjectPath);

	void BindEditTracking();
	void UnbindEditTracking();
	void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent);

	/** Applying a material function does not call PostEditChange on it, but it always marks its package dirty. */
	void OnPackageMarkedDirty(UPackage* InPackage, bool bInWasDirty);
	void MarkEdited(UMaterialInterface const* InMaterial);

	/** Decides which of the edited assets changed in a way that needs a recompile, and queues those for sending. */
	void CollectChangedMaterials();

	TUniquePtr<UE::Cook::FODSCServer> Server;
	FTSTicker::FDelegateHandle TickerHandle;
	FTSTicker::FDelegateHandle StartupTickerHandle;
	FDelegateHandle ThrottleOptOutHandle;
	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle PackageDirtyHandle;
	TArray<FString> ServerPlatformNames;

	double LastHeartbeatTime = 0.0;
	int32 LastLoggedConnections = 0;
	bool bSendOnApply = true;

	/**
	 * Assets the user edited since the last tick, by object path. A path is not an object pointer because applying a material
	 * replaces the asset with a copy. The edit is judged on the next tick, when the whole change has been applied.
	 */
	TSet<FName> EditedPaths;

	/** The shader map id hash of each asset the last time it was judged or sent, so a change that needs no recompile is not sent. */
	TMap<FName, uint64> LastShaderMapHashes;

	/** Edited assets that need a recompile on the clients, sent as one message at the end of the tick. */
	TSet<FString> PathsToSend;
};
