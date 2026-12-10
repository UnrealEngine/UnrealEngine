// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using AutomationTool;
using UnrealBuildTool;
using Gauntlet;

namespace Turnkey
{
	static class TurnkeyGauntletUtils
	{

		static public ITargetDevice GetGauntletDevice(DeviceInfo Device)
		{
			IDeviceFactory Factory = Gauntlet.Utils.InterfaceHelpers.FindImplementations<IDeviceFactory>()
				.Where(F => F.CanSupportPlatform(Device.Platform))
				.FirstOrDefault();

			if (Factory == null)
			{
				return null;
			}

			return Factory.CreateDevice(Device.Name, null);
		}

		static public List<ITargetDevice> GetGauntletDevices(List<DeviceInfo> Devices)
		{
			return Devices.Select(x => GetGauntletDevice(x)).Where(x => x != null).ToList();
		}


	}
}
