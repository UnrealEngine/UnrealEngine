// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// A platform-specific diagnostic capture that runs on the client's device for the duration of a test.
	///
	/// Implementations live in platform extensions, so this assembly has no compile-time knowledge of them and
	/// resolves them by reflection instead. Each implementation decides for itself whether a given command line
	/// asks for it and whether it can run on a given platform, which keeps all platform-specific naming out of
	/// the shared code. See IPlatformFirmwareHandler for the same pattern applied to firmware.
	///
	/// Implementations must have a public parameterless constructor, otherwise they are silently skipped by
	/// Utils.InterfaceHelpers.FindImplementations.
	/// </summary>
	public interface IPlatformCaptureHandler
	{
		/// <summary>Human-readable name for this capture, used in log messages.</summary>
		string DisplayName { get; }

		/// <summary>True if this handler is asked for by the given command line.</summary>
		bool IsRequested(IEnumerable<string> Params);

		/// <summary>True if this handler is able to run on the given platform.</summary>
		bool CanSupportPlatform(UnrealTargetPlatform Platform);

		/// <summary>Parameters this handler contributes to the test's command line help.</summary>
		IEnumerable<GauntletParamDescription> GetSupportedParameters();

		/// <summary>
		/// Applies the command line to this handler. Called once, only when the handler has been requested and
		/// the platform is supported. May throw to fail the run on a fatal misconfiguration.
		/// </summary>
		void Initialize(IEnumerable<string> Params);

		/// <summary>
		/// Nominal length in minutes of the capture being gathered next. Labels the results and may select how
		/// they are judged.
		/// </summary>
		int CaptureDurationMinutes { get; set; }

		/// <summary>True once a step has failed. The host should fail the test when this is set.</summary>
		bool Failed { get; }

		/// <summary>Directory results were written to, or null if nothing has been gathered yet.</summary>
		string OutputDirectory { get; }

		/// <summary>Wire to the client role's ConfigureDevice. Arms the capture before the app is launched.</summary>
		void ConfigureDevice(ITargetDevice Device);

		/// <summary>Stops the capture and copies its results into ArtifactPath. Safe to call more than once.</summary>
		void GatherResults(string ArtifactPath);

		/// <summary>Returns the device to its default behavior. Must run while the device is still reserved.</summary>
		void Cleanup(bool IsLastPass);
	}

	/// <summary>
	/// Discovery for IPlatformCaptureHandler implementations.
	/// </summary>
	public static class PlatformCaptureHandlers
	{
		private static IReadOnlyList<IPlatformCaptureHandler> CachedHandlers;

		/// <summary>
		/// All capture handlers present in this workspace. Cached, as FindImplementations constructs a fresh
		/// instance of every implementation on each call and this is used from more than one place.
		/// </summary>
		public static IReadOnlyList<IPlatformCaptureHandler> FindAll()
		{
			CachedHandlers ??= Utils.InterfaceHelpers.FindImplementations<IPlatformCaptureHandler>(true).ToList();
			return CachedHandlers;
		}

		/// <summary>
		/// True if a handler is asked for by the given command line and is able to run on the given platform.
		///
		/// Unlike FindRequested this has no side effects - it neither initializes a handler nor warns - so it is
		/// safe for callers that just need to know whether a capture will happen, such as test reporting.
		/// </summary>
		public static bool IsCaptureRequestedAndSupported(IEnumerable<string> Params, UnrealTargetPlatform Platform)
		{
			return FindAll().Any(Handler => Handler.IsRequested(Params) && Handler.CanSupportPlatform(Platform));
		}

		/// <summary>
		/// Returns the initialized handler asked for by the given command line, or null if none was asked for.
		///
		/// Requesting a handler on a platform it does not support is a warning rather than an error, so that the
		/// test still runs - only the capture is skipped.
		/// </summary>
		public static IPlatformCaptureHandler FindRequested(IEnumerable<string> Params, UnrealTargetPlatform Platform)
		{
			// Select on platform as well as request, so that handlers sharing a command line cannot shadow each other
			List<IPlatformCaptureHandler> Requested = FindAll().Where(Handler => Handler.IsRequested(Params)).ToList();
			if (Requested.Count == 0)
			{
				return null;
			}

			IPlatformCaptureHandler Supported = Requested.FirstOrDefault(Handler => Handler.CanSupportPlatform(Platform));
			if (Supported == null)
			{
				Log.Warning("{Handler} capture was requested but is not supported on {Platform}. The test will run without it.", Requested[0].DisplayName, Platform);
				return null;
			}

			Supported.Initialize(Params);
			Log.Verbose("Using {Handler} capture handler for {Platform}", Supported.DisplayName, Platform);

			return Supported;
		}
	}
}
