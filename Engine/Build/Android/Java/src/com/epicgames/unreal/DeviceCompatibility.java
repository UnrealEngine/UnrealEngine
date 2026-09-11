package com.epicgames.unreal;

import java.util.Arrays;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;

/**
 * Checks that this device can run the engine's 64 bit native code (UEBuildAndroid builds arm64/x64
 * only). An ARMv7 only CPU or a 32 bit kernel can still install the APK when a dependency AAR
 * ships armeabi-v7a libraries, then libUnreal.so fails with an uncaught UnsatisfiedLinkError and
 * the game vanishes silently. If 32 bit builds are ever revived, compare against the ABIs the
 * build actually shipped instead.
 *
 * Must not call native code, or touch a class that does; it runs exactly when the native
 * libraries cannot be loaded.
 */
public class DeviceCompatibility
{
	public static Logger Log = new Logger("UE", "DeviceCompat");

	/** Shared with the config rules "device not supported" dialog; games localize them in their res overlays. */
	private static final String CaptionResource = "CR_Caption_DeviceNotSupported";
	private static final String MessageResource = "CR_Info_RequiresARM64";
	private static final String QuitButtonResource = "CR_Button_Quit";

	private static final String DefaultCaption = "Device Not Supported";
	// architecture neutral, the engine also builds x86_64
	private static final String DefaultMessage = "This game requires a 64 bit kernel.";
	private static final String DefaultQuitButton = "Quit";

	/** True if this device can execute the 64 bit native code the engine is built as. */
	public static boolean isDeviceArchitectureSupported()
	{
		// empty on a 32 bit kernel even when /proc/cpuinfo reports aarch64
		String[] Supported64BitABIs = Build.SUPPORTED_64_BIT_ABIS;
		return Supported64BitABIs != null && Supported64BitABIs.length > 0;
	}

	/**
	 * Shows the non dismissable "device not supported" dialog and quits once the player
	 * acknowledges it. Posted rather than shown inline so it is safe to call from onCreate.
	 */
	public static void showUnsupportedDeviceDialog(final Activity InActivity)
	{
		Log.error("This device cannot run this build of the game, it has no 64 bit ABI.");
		Log.error("  " + Build.MANUFACTURER + " " + Build.MODEL + " (" + Build.DISPLAY + "), Android " + Build.VERSION.RELEASE);
		Log.error("  SUPPORTED_ABIS: " + Arrays.toString(Build.SUPPORTED_ABIS));

		new Handler(Looper.getMainLooper()).post(new Runnable()
		{
			@Override
			public void run()
			{
				if (InActivity.isFinishing())
				{
					return;
				}

				AlertDialog.Builder Dialog = new AlertDialog.Builder(InActivity);
				Dialog.setCancelable(false);
				Dialog.setTitle(getResourceStringOrDefault(InActivity, CaptionResource, DefaultCaption));
				Dialog.setMessage(getResourceStringOrDefault(InActivity, MessageResource, DefaultMessage));
				Dialog.setPositiveButton(getResourceStringOrDefault(InActivity, QuitButtonResource, DefaultQuitButton), new DialogInterface.OnClickListener()
				{
					@Override
					public void onClick(DialogInterface InDialog, int Id)
					{
						InDialog.dismiss();
						System.exit(0);
					}
				});
				Dialog.create().show();
			}
		});
	}

	private static String getResourceStringOrDefault(Activity InActivity, String ResourceName, String DefaultString)
	{
		try
		{
			int ResourceId = InActivity.getResources().getIdentifier(ResourceName, "string", InActivity.getPackageName());
			return (ResourceId < 1) ? DefaultString : InActivity.getString(ResourceId);
		}
		catch (Exception e)
		{
			return DefaultString;
		}
	}
}
