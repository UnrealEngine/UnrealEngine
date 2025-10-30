// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal.download.fetch;

import com.epicgames.unreal.Logger;

public class FetchManagerInterfaceHelper {

	public static void InitSharedManager(boolean bUseNewImplementation)
	{
		if (SharedManager == null) {
			if (bUseNewImplementation) {
				Log.debug("Using new fetch manager implementation");
				SharedManager = FetchManagerNew.GetSharedManager();
			} else {
				Log.debug("Using old fetch manager implementation");
				SharedManager = FetchManagerOld.GetSharedManager();
			}
		} else {
			Log.debug("InitSharedManager: ignoring subsequent calls");
		}
	}

	public static FetchManagerInterface GetSharedManager()
	{
		if (SharedManager == null) {
			Log.debug("GetSharedManager() called too early, InitSharedManager not yet called!");
			SharedManager = FetchManagerOld.GetSharedManager();
		}
		return SharedManager;
	}

	private static Logger Log = new Logger("UE", "FetchManagerInterfaceHelper");
	private static FetchManagerInterface SharedManager = null;
}
