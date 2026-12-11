// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactInstallToast.h"
#include "ArtifactInstaller.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

namespace UE::ArtifactInstaller::UI::Private
{
static FArtifactInstallToast* GArtifactInstallToast = nullptr;

FArtifactInstallToast* GetGlobalArtifactInstallToast()
{
	return GArtifactInstallToast;
}
}

class FArtifactInstallerUIModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		using namespace UE::ArtifactInstaller::UI::Private;
		Toast = MakeUnique<FArtifactInstallToast>();
		GArtifactInstallToast = Toast.Get();

		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		StartedHandle = Installer.OnRequestStarted().AddRaw(Toast.Get(), &FArtifactInstallToast::OnRequestStarted);
		StatusHandle = Installer.OnRequestStatusChanged().AddRaw(Toast.Get(), &FArtifactInstallToast::OnRequestStatusChanged);
		CanceledHandle = Installer.OnRequestCancelled().AddRaw(Toast.Get(), &FArtifactInstallToast::OnRequestCanceled);
	}

	virtual void ShutdownModule() override
	{
		using namespace UE::ArtifactInstaller::UI::Private;
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		Installer.OnRequestStarted().Remove(StartedHandle);
		Installer.OnRequestStatusChanged().Remove(StatusHandle);
		Installer.OnRequestCancelled().Remove(CanceledHandle);
		StartedHandle.Reset();
		StatusHandle.Reset();
		CanceledHandle.Reset();

		if (Toast)
		{
			Toast->Shutdown();
		}
		GArtifactInstallToast = nullptr;
		Toast.Reset();
	}

private:
	TUniquePtr<UE::ArtifactInstaller::UI::Private::FArtifactInstallToast> Toast;
	FDelegateHandle StartedHandle;
	FDelegateHandle StatusHandle;
	FDelegateHandle CanceledHandle;
};

IMPLEMENT_MODULE(FArtifactInstallerUIModule, ArtifactInstallerUI)
