// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;

namespace UnrealToolbox
{
	partial class SelfUpdateViewModel : ObservableObject
	{
		[ObservableProperty]
		[NotifyPropertyChangedFor(nameof(AboutToolTip))]
		[NotifyCanExecuteChangedFor(nameof(UpdateAndRestartCommand))]
		bool _isUpdateAvailable;

		public string AboutToolTip => IsUpdateAvailable ? "About (update available)" : "About";
		public IRelayCommand UpdateAndRestartCommand { get; }

		public SelfUpdateViewModel(Action requestUpdateRestart)
		{
			UpdateAndRestartCommand = new RelayCommand(requestUpdateRestart, () => IsUpdateAvailable);
		}
	}
}
