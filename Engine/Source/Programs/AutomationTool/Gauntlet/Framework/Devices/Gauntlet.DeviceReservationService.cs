// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using AutomationTool.DeviceReservation;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Devices;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.DependencyInjection;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics;
using System.Linq;
using System.Net.Http;
using UnrealBuildTool;

#nullable enable

namespace Gauntlet
{
	/// <summary>
	/// An IDeviceReservationService provides a mechanism to obtain devices from an external service
	/// </summary>
	public interface IDeviceReservationService : IDisposable
	{
		public class Options
		{ }

		static virtual bool Enabled { get; }
		List<ITargetDevice> ReservedDevices { get; }
		bool CanSupportDeviceConstraint(UnrealDeviceTargetConstraint Constraint);
		bool ReserveDevicesFromService(IEnumerable<UnrealDeviceTargetConstraint> RequestedDevices, Options? Options);
		void ReleaseDevices(IEnumerable<ITargetDevice> Devices, Options? Options);
		void ReportDeviceError(string DeviceName, string ErrorMessage);
		void ReportDeviceError(DeviceDefinition Definition, string ErrorMessage) => ReportDeviceError(Definition.Name, ErrorMessage);
	}

	/// <summary>
	/// Implemented by devices that can report the major version of the OS they are running
	/// </summary>
	public interface IDeviceOSVersion
	{
		/// <summary>
		/// Major version of the device OS, or 0 if it could not be determined
		/// </summary>
		int OSMajorVersion { get; }
	}

	/// <summary>
	/// Hardware class of a console kit. Names are written verbatim into the device's Kit- tag
	/// </summary>
	public enum EDeviceKitType
	{
		Unknown,
		DevKit,
		TestKit
	}

	/// <summary>
	/// Implemented by devices that can tell a devkit from a testkit
	/// </summary>
	public interface IDeviceKitType
	{
		/// <summary>
		/// Kit type of the device, or Unknown if it could not be determined
		/// </summary>
		EDeviceKitType KitType { get; }
	}

	/// <summary>
	/// Horde Service. Enabled by providing the base url via -DeviceURL= and pool via -DevicePool=
	/// </summary>
	public class HordeDeviceReservationService : IDeviceReservationService
	{
		public class Options : IDeviceReservationService.Options
		{
			/// <summary>
			/// If true, reservations will be force deleted.
			/// Force deleted reservations will also clean any associated reservation blocks regardless of future steps
			/// </summary>
			public bool bForceDelete { get; set; } = true;
		}

		/// <summary>
		/// Whether or not this reservation service is enabled
		/// </summary>
		public static bool Enabled
			=> (Horde.IsHordeJob || Globals.Params.ParseParam("EnableHordeDeviceReservations"))
			&& CommandUtils.ParseParam(Globals.Params.AllArguments, "DeviceURL")
			&& CommandUtils.ParseParam(Globals.Params.AllArguments, "DevicePool");

		/// <summary>
		/// List of devices reserved from this service
		/// </summary>
		public List<ITargetDevice> ReservedDevices { get; protected set; } = new List<ITargetDevice>();

		/// <summary>
		/// The base URL of the horde service to request devices from
		/// </summary>
		[AutoParam("")]
		public string DeviceURL { get; protected set; } = string.Empty;

		/// <summary>
		/// Name of the horde device pool to request devices from
		/// </summary>
		[AutoParamWithNames(Default: "", "DevicePool")]
		public string DevicePoolID { get; protected set; } = string.Empty;

		/// <summary>
		/// If true, the horde agent will have it's name appended as a required tag
		/// This is useful in instances where you want an agent to use a limited number of devices in a larger pool
		/// </summary>
		[AutoParam(false)]
		public bool UseAgentTag;

		/// <summary>
		/// Kits another host holds are handed back and another is requested, up to this many in one reservation
		/// </summary>
		[AutoParam(20)]
		public int DeviceReservationMaxHeldDevices;

		/// <summary>
		/// The step-wide install state a lease answer changes, captured before a kit's answer is merged
		/// </summary>
		private readonly record struct InstallVerdict(bool ReservationBlock, bool SkipInstallFromReservationBlockOnly, bool? IsInstallStep, bool SkipInstall, bool FullClean)
		{
			public static InstallVerdict Capture()
				=> new(DevicePool.DeviceReservationBlock, DevicePool.SkipInstallFromReservationBlockOnly, DevicePool.IsInstallStep, DevicePool.SkipInstall, DevicePool.FullClean);

			public void Restore()
			{
				DevicePool.DeviceReservationBlock = ReservationBlock;
				DevicePool.SkipInstallFromReservationBlockOnly = SkipInstallFromReservationBlockOnly;
				DevicePool.IsInstallStep = IsInstallStep;
				DevicePool.SkipInstall = SkipInstall;
				DevicePool.FullClean = FullClean;
			}
		}

		/// <summary>
		/// HTTP client used to collect horde information
		/// </summary>
		private static HordeHttpClient? HordeClient = null;

		/// <summary>
		/// ID of the actively running horde job
		/// </summary>
		private static JobId HordeJobId = default;

		/// <summary>
		/// ID of the actively running horde step
		/// </summary>
		private static JobStepId HordeStepId = default;

		/// <summary>
		/// Endpoint for reservations
		/// </summary>
		private Uri ReservationServerUri;

		/// <summary>
		/// Device to reservation lookup
		/// </summary>
		private Dictionary<ITargetDevice, DeviceReservationAutoRenew> ServiceReservations = new Dictionary<ITargetDevice, DeviceReservationAutoRenew>();

		/// <summary>
		/// Target device info, private for reservation use
		/// </summary>
		private Dictionary<ITargetDevice, DeviceDefinition> ServiceDeviceInfo = new Dictionary<ITargetDevice, DeviceDefinition>();

		private Dictionary<ITargetDevice, bool> InitialConnectionState = new Dictionary<ITargetDevice, bool>();

		/// <summary>
		/// How many kits this service holds from each reservation; read while reserving, while a release on another thread may be updating it
		/// </summary>
		private readonly ConcurrentDictionary<Guid, int> HeldKitsPerReservation = new ConcurrentDictionary<Guid, int>();

		/// <summary>
		/// Kit names as the device service knows them, with the Stopwatch timestamp of the problem report it accepted
		/// </summary>
		private readonly ConcurrentDictionary<string, long> AcceptedProblemReports = new(StringComparer.OrdinalIgnoreCase);

		private bool? IsInstallStep
		{
			get
			{
				return DevicePool.IsInstallStep;
			}
			set
			{
				DevicePool.IsInstallStep = value;
			}
		}

		static HordeDeviceReservationService()
		{
			if (Enabled)
			{
				HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>().CreateHttpClient();

				try
				{
					// Allow these to throw null
					string JobIdEnvVar = HordeEnvVars.JobId!;
					HordeJobId = JobId.Parse(JobIdEnvVar);

					string StepIdEnvVar = HordeEnvVars.StepId!;
					HordeStepId = JobStepId.Parse(StepIdEnvVar);
				}
				catch
				{
					Log.Verbose("Failed to parse Job or Step Id environment variable - some device reservation blocks may not be considered.");
					return;
				}

				try
				{
					GetJobBatchResponse Batch = GetBatchInfo(GetJobInfo());
					GetJobStepResponse Step = GetStepInfo(Batch);
					if (Step.Annotations != null && Step.Annotations.TryGetValue("DeviceReserve", out string? Value))
					{
						bool InstallStep = false;
						if (Value.Equals("Begin", StringComparison.InvariantCultureIgnoreCase))
						{
							Log.Verbose("Detected running step as the beginning of a reservation block. Any devices used will be cleaned");
							InstallStep = true;
						}
						else if (Value.Equals("Install", StringComparison.InvariantCultureIgnoreCase))
						{
							Log.Verbose("Detected running step as an explicit install step within a reservation block. Any devices used will be cleaned");
							InstallStep = true;
						}
						else if (Value.Equals("End", StringComparison.OrdinalIgnoreCase))
						{
							Log.Verbose("Detected running step as the final step within a reservation block.");
							DevicePool.DeviceReservationBlockFinalStep = true;
							DevicePool.SkipInstallFromReservationBlockOnly = !Globals.Params.ParseParams("SkipInstall", "SkipCopy", "SkipDeploy");
						}

						if (InstallStep)
						{
							DevicePool.IsInstallStep = true;
							DevicePool.DeviceReservationBlock = true;
							DevicePool.SkipInstall = false;
							DevicePool.FullClean = true;
						}
					}
					else
					{
						// Walk back to the nearest Begin or End: a Begin owns this step, an End on an earlier step closes its block
						List<GetJobStepResponse> PreviousSteps = Batch.Steps.TakeWhile(PreviousStep => PreviousStep.Id != Step.Id).ToList();
						for (int Index = PreviousSteps.Count - 1; Index >= 0; --Index)
						{
							IReadOnlyDictionary<string, string>? PreviousAnnotations = PreviousSteps[Index].Annotations;
							if (PreviousAnnotations == null || !PreviousAnnotations.TryGetValue("DeviceReserve", out Value))
							{
								continue;
							}
							if (Value.Equals("Begin", StringComparison.InvariantCultureIgnoreCase))
							{
								Log.Verbose("Detected running step is within a reservation block. Any devices used will skip installations unless the lease, its absence, or the kit says otherwise");
								DevicePool.IsInstallStep = false;
								DevicePool.DeviceReservationBlock = true;
								DevicePool.SkipInstall = true;
								DevicePool.FullClean = false;
								DevicePool.SkipInstallFromReservationBlockOnly = !Globals.Params.ParseParams("SkipInstall", "SkipCopy", "SkipDeploy");
								break;
							}
							if (Value.Equals("End", StringComparison.InvariantCultureIgnoreCase))
							{
								break;
							}
						}

						if (Step.Id == Batch.Steps.Last().Id)
						{
							DevicePool.DeviceReservationBlockFinalStep = true;
						}
					}
				}
				catch (Exception Ex)
				{
					Log.Info("Encountered an {ExceptionType} when trying to determine if a Horde device reservation block is active. - some device reservation blocks may not be considered", Ex.GetType().Name);
					Log.Verbose("{Exception}", Ex.Message);
					return;
				}
			}
		}

		public HordeDeviceReservationService()
		{
			AutoParam.ApplyParamsAndDefaults(this, Globals.Params.AllArguments);

			if (!Uri.TryCreate(DeviceURL, UriKind.Absolute, out ReservationServerUri!))
			{
				throw new AutomationException("Failed to resolve \"{0}\" as a valid URI", DeviceURL);
			}
		}

		#region IDisposable
		private bool bDisposed;
		~HordeDeviceReservationService()
		{
			Dispose(false);
		}

		public void Dispose()
		{
			Dispose(true);
		}

		public void Dispose(bool bDisposing)
		{
			if (bDisposed)
			{
				return;
			}

			if (bDisposing)
			{
				ReleaseDevices(ReservedDevices);
			}

			bDisposed = true;
			GC.SuppressFinalize(this);
		}
		#endregion

		public virtual bool CanSupportDeviceConstraint(UnrealDeviceTargetConstraint Constraint)
		{
			// By default, do not support desktops. Can be overridden in a subtype
			UnrealTargetPlatform[] SupportedPlatforms = UnrealTargetPlatform.GetValidPlatforms()
				.Where(Platform => !Platform.IsInGroup(UnrealPlatformGroup.Desktop))
				.ToArray();

			if (Constraint.Platform == null || !SupportedPlatforms.Contains(Constraint.Platform.Value))
			{
				// If an unsupported device, we can't reserve it
				Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to reserve service device of type: {Type}", Constraint.Platform);
				return false;
			}

			if (!string.IsNullOrEmpty(Constraint.Model))
			{
				// if specific device model, we can't currently reserve it from (legacy) service
				if (DeviceURL.ToLower().Contains("deviceservice.epicgames.net"))
				{
					Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to reserve service device of model: {Model} on legacy service", Constraint.Model);
					return false;
				}
			}

			return true;
		}

		bool IDeviceReservationService.ReserveDevicesFromService(IEnumerable<UnrealDeviceTargetConstraint> RequestedConstraints, IDeviceReservationService.Options? Options) 
			=> ReserveDevicesFromService(RequestedConstraints, Options as Options);

		public virtual bool ReserveDevicesFromService(IEnumerable<UnrealDeviceTargetConstraint> RequestedConstraints, Options? Options = null)
		{
			// Ensure no duplicate requests of an explicit device
			HashSet<string> DeviceNames = new HashSet<string>();
			foreach (UnrealDeviceTargetConstraint Constraint in RequestedConstraints)
			{
				if (!string.IsNullOrEmpty(Constraint.DeviceName))
				{
					if (DeviceNames.Contains(Constraint.DeviceName))
					{
						Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Attempted to make a reservation for multiple devices using the same device name {DeviceName}. This is not supported.", Constraint.DeviceName);
						return false;
					}

					DeviceNames.Add(Constraint.DeviceName);
				}
			}

			// The install flags are shared by the step's devices: the first verdict replaces the annotation guess, later devices can only add an install
			bool? bStepSkipInstall = null;
			List<ITargetDevice> ScopeReservedDevices = new List<ITargetDevice>();

			// If someone is trying to repro locally without the proper horde envvars, this will throw, before any kit is acquired
			// We can't guarantee to get the right device without an agent name, so this is preferred over silently reserving a default device
			string? AgentName = UseAgentTag ? GetBatchInfo(GetJobInfo()).AgentId : null;

			// A held kit's constraint is requested again before the next role
			List<UnrealDeviceTargetConstraint> Constraints = RequestedConstraints.ToList();
			HashSet<string> HandedBackNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int Index = 0; Index < Constraints.Count; ++Index)
			{
				UnrealDeviceTargetConstraint Constraint = Constraints[Index];
				Reservation.Tags Tags = Tags = Constraint.Tags;
				if (!string.IsNullOrEmpty(AgentName))
				{
					Tags = Tags.Clone();
					Tags.AddTag(AgentName, Reservation.Tags.Type.Required);
				}

				long RequestTicks = Stopwatch.GetTimestamp();
				DeviceReservationAutoRenew DeviceReservation;
				try
				{
					Reservation NewReservation = Reservation.Create(ReservationServerUri, [Constraint.FormatWithIdentifier()], TimeSpan.FromMinutes(10), RetryMax: 0, PoolID: DevicePoolID, DeviceName: Constraint.DeviceName, Tags);
					DeviceReservation = new DeviceReservationAutoRenew(DeviceURL, NewReservation);
				}
				catch
				{
					// Hand back every kit acquired so far, as the other failure exits do, then rethrow
					DevicePool.Instance.ReleaseDevices(ScopeReservedDevices);
					throw;
				}

				if (DeviceReservation == null || DeviceReservation.Devices.Count != 1)
				{
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to make device registration with constraint {Constraint}", Constraint);
					return false;
				}

				// A kit handed back below must not shape the step's install verdict
				InstallVerdict VerdictBefore = InstallVerdict.Capture();
				bool? bStepSkipInstallBefore = bStepSkipInstall;

				bool? bSkipInstallForDevice = null;
				if (DevicePool.DeviceReservationBlock = DeviceReservation.InstallRequired != null)
				{
					// The lease answer confirms the block even when the annotation lookup failed, so the block-only flag is derived here as well
					DevicePool.SkipInstallFromReservationBlockOnly = !Globals.Params.ParseParams("SkipInstall", "SkipCopy", "SkipDeploy");
					// A true answer makes a step without a command-line skip the lease's installer from then on, so a same-lease retry that answers false still installs. Steps with a command-line skip keep the first answer, as before.
					IsInstallStep = DeviceReservation.InstallRequired == true && DevicePool.SkipInstallFromReservationBlockOnly ? true : (IsInstallStep ?? (DeviceReservation.InstallRequired == true));
					bSkipInstallForDevice = DeviceReservation.InstallRequired == false && IsInstallStep == false;
				}
				else if (DevicePool.SkipInstallFromReservationBlockOnly && IsInstallStep != true)
				{
					// The service has no block lease for this step, so nothing vouches for an install on the kit: install and full-clean, and the block flag stays false because no lease pins the kit. A command-line skip is never cleared.
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "No reservation block lease covers this step. Treating {DeviceName} as a fresh kit and installing.", DeviceReservation.Devices[0].Name);
					bSkipInstallForDevice = false;
				}
				if (bSkipInstallForDevice != null)
				{
					// The step installs when any of its devices needs it
					bStepSkipInstall = bStepSkipInstall == null ? bSkipInstallForDevice : bStepSkipInstall.Value && bSkipInstallForDevice.Value;
					DevicePool.SkipInstall = bStepSkipInstall.Value;
					DevicePool.FullClean = !DevicePool.SkipInstall;
				}

				// Construct a definition from the reservation
				Device Device = DeviceReservation.Devices[0];
				DeviceDefinition DeviceDefinition = new DeviceDefinition()
				{
					Address = Device.IPOrHostName,
					Name = Device.Name,
					Platform = UnrealTargetPlatform.Parse(UnrealTargetPlatform.GetValidPlatformNames().First(Entry => Entry == Device.Type.Replace("-DevKit", "", StringComparison.OrdinalIgnoreCase))),
					DeviceData = Device.DeviceData,
					Model = Device.Model,
					Tags = Device.Tags
				};

				EPerfSpec PerfSpec = EPerfSpec.Unspecified;
				if (!string.IsNullOrEmpty(Device.PerfSpec) && !Enum.TryParse(Device.PerfSpec, true, out PerfSpec))
				{
					throw new AutomationException("Unable to convert perfspec '{0}' into an EPerfSpec", Device.PerfSpec);
				}
				DeviceDefinition.PerfSpec = PerfSpec;

				ITargetDevice TargetDevice = DevicePool.Instance.CreateAndRegisterDeviceFromDefinition(DeviceDefinition, Constraint, this, null, out Exception CreationFailure);

				// Force-deleting a block this service already holds a kit from would strip that kit's reservation
				bool bSharesBlock = HeldKitsPerReservation.TryGetValue(DeviceReservation.ReservationGuid, out int HeldKits) && HeldKits > 0;
				if (TargetDevice == null && CreationFailure is DeviceHeldByOtherHostException && string.IsNullOrEmpty(Constraint.DeviceName) && !bSharesBlock
					&& HandedBackNames.Count < DeviceReservationMaxHeldDevices && !HandedBackNames.Contains(DeviceDefinition.Name) && !Globals.CancelSignalled
					&& WasProblemReportAccepted(DeviceDefinition.Name, RequestTicks))
				{
					// The service excludes the kit now; force-delete its reservation, block included, so the next request is not answered with the same block
					DeviceReservation.ForceDelete = true;
					DeviceReservation.Dispose();
					if (DeviceReservation.DeleteAccepted && !Globals.CancelSignalled)
					{
						HandedBackNames.Add(DeviceDefinition.Name);
						VerdictBefore.Restore();
						bStepSkipInstall = bStepSkipInstallBefore;
						Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Device {DeviceName} is held by another host; requesting another ({HeldDevices} of {MaxHeldDevices} handed back in this reservation)", DeviceDefinition.Name, HandedBackNames.Count, DeviceReservationMaxHeldDevices);
						--Index;
						continue;
					}
					Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Device {DeviceName} is held by another host and its reservation was not handed back ({Reason}); failing the reservation", DeviceDefinition.Name, Globals.CancelSignalled ? "run cancelled" : "delete not accepted");
				}

				// If a device from service can't be added, fail reservation and cleanup devices
				if (TargetDevice == null)
				{
					// If some devices from reservation have been created, release them which will also dispose of reservation
					if (ScopeReservedDevices.Count > 0)
					{
						DevicePool.Instance.ReleaseDevices(ScopeReservedDevices);
					}

					// Cancel this reservation (already disposed when a held kit's delete failed)
					DeviceReservation.Dispose();

					Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to make device registration: device registration failed for {Platform}:{DeviceName}", DeviceDefinition.Platform, DeviceDefinition.Name);
					return false;
				}
				else
				{
					ScopeReservedDevices.Add(TargetDevice);
					ReservedDevices.Add(TargetDevice);
					ServiceDeviceInfo.Add(TargetDevice, DeviceDefinition);
					ServiceReservations.Add(TargetDevice, DeviceReservation);
					HeldKitsPerReservation.AddOrUpdate(DeviceReservation.ReservationGuid, 1, (Key, HeldKits) => HeldKits + 1);
					InitialConnectionState.Add(TargetDevice, TargetDevice.IsConnected);

					if (!UpdateAndVerifyDeviceReportedTags(TargetDevice, DeviceDefinition, Tags))
					{
						// Through the pool, so the disposed devices also leave its available list
						DevicePool.Instance.ReleaseDevices(ScopeReservedDevices);
						return false;
					}
				}
			}

			if (ScopeReservedDevices.Count == RequestedConstraints.Count())
			{
				return true;
			}

			Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to reserve all devices from service.");
			return false;
		}

		// Tag writes replace the whole list, so these prefixes are what separate our tags from everyone else's
		private const string OSTagPrefix = "OS-";
		private const string KitTagPrefix = "Kit-";

		/// <summary>
		/// Records what the reserved device reports about itself (OS version, kit type) as Tags, so later reservations can filter on them.
		/// </summary>
		/// <returns>False if the device reports a tag the request rules out, meaning it must not be used</returns>
		private static bool UpdateAndVerifyDeviceReportedTags(ITargetDevice Device, DeviceDefinition Definition, Reservation.Tags? RequestedTags)
		{
			// Only build machines should mutate shared farm records, and only some platforms can report anything
			if (HordeClient == null || !CommandUtils.IsBuildMachine || Device.Platform == null)
			{
				return true;
			}

			try
			{
				// Keyed by the prefix each reported tag replaces
				Dictionary<string, string> ReportedTags = new Dictionary<string, string>();

				int MajorVersion = (Device as IDeviceOSVersion)?.OSMajorVersion ?? 0;
				if (MajorVersion > 0)
				{
					// Hyphenated so the tag survives BuildGraph -> UAT -> Gauntlet without quoting
					ReportedTags.Add(OSTagPrefix, $"{OSTagPrefix}{Device.Platform.Value}-{MajorVersion}");
				}

				IDeviceKitType? KitSource = Device as IDeviceKitType;
				EDeviceKitType KitType = KitSource?.KitType ?? EDeviceKitType.Unknown;
				if (KitType != EDeviceKitType.Unknown)
				{
					ReportedTags.Add(KitTagPrefix, $"{KitTagPrefix}{KitType}");
				}
				else if (KitSource != null && RequestedTags?.BlockedTags?.Any(Tag => Tag.StartsWith(KitTagPrefix, StringComparison.OrdinalIgnoreCase)) == true)
				{
					// An unclassified kit may be the very kind the request blocks
					Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Device {DeviceName} could not report its kit type, which the request filters on. Releasing it so the request can be re-matched.", Definition.Name);
					return false;
				}

				if (ReportedTags.Count == 0)
				{
					return true;
				}

				List<string> ExistingTags = Definition.Tags ?? new List<string>();
				List<string> NewTags = ExistingTags
					.Where(Tag => !ReportedTags.Keys.Any(Prefix => Tag.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase)))
					.Concat(ReportedTags.Values)
					.ToList();

				if (NewTags.Count != ExistingTags.Count || ReportedTags.Values.Any(Tag => !ExistingTags.Contains(Tag, StringComparer.OrdinalIgnoreCase)))
				{
					// A failed write must not skip the checks below
					try
					{
						// Ids are fixed when a device is created, so a renamed device no longer matches its sanitized name
						string HordeDeviceId = HordeClient.GetDevicesAsync().Result.FirstOrDefault(Entry => string.Equals(Entry.Name, Definition.Name, StringComparison.OrdinalIgnoreCase))?.Id
							?? DeviceId.Sanitize(Definition.Name).ToString();
						HttpResponseMessage Response = HordeClient.PutDeviceUpdateAsync(HordeDeviceId, new UpdateDeviceRequest { Tags = NewTags }).Result;

						if (Response.IsSuccessStatusCode)
						{
							Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Tagged device {DeviceName} with {Tags}", Definition.Name, string.Join(", ", ReportedTags.Values));
						}
						else
						{
							Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Failed to update reported tags on device {DeviceName}: {StatusCode}", Definition.Name, Response.StatusCode);
						}
					}
					catch (Exception Ex)
					{
						Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to update reported tags on device {DeviceName}: {Message}", Definition.Name, Ex.Message);
					}
				}

				// Reserving on a stale or missing tag would test on the wrong device. The record is corrected above first, so the retry can't be handed this device again
				foreach (KeyValuePair<string, string> Reported in ReportedTags)
				{
					string? RequiredTag = RequestedTags?.RequiredTags?.FirstOrDefault(Tag => Tag.StartsWith(Reported.Key, StringComparison.OrdinalIgnoreCase));
					if (RequiredTag != null && !RequiredTag.Equals(Reported.Value, StringComparison.OrdinalIgnoreCase))
					{
						Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Device {DeviceName} reports {ActualTag} but {RequiredTag} was required. Releasing it so the request can be re-matched.", Definition.Name, Reported.Value, RequiredTag);
						return false;
					}

					if (RequestedTags?.BlockedTags?.Contains(Reported.Value, StringComparer.OrdinalIgnoreCase) == true)
					{
						Log.Info(KnownLogEvents.Gauntlet_DeviceEvent, "Device {DeviceName} reports {ActualTag}, which the request blocks. Releasing it so the request can be re-matched.", Definition.Name, Reported.Value);
						return false;
					}
				}

				return true;
			}
			catch (Exception Ex)
			{
				Log.Warning(KnownLogEvents.Gauntlet_DeviceEvent, "Unable to read reported tags on device {DeviceName}: {Message}", Definition.Name, Ex.Message);
				return true;
			}
		}

		void IDeviceReservationService.ReleaseDevices(IEnumerable<ITargetDevice> Devices, IDeviceReservationService.Options? Options)
			=> ReleaseDevices(Devices, Options as Options);

		/// <summary>
		/// Release all devices in the provided list from our reserved list
		/// </summary>
		/// <param name="DeviceList"></param>
		public void ReleaseDevices(IEnumerable<ITargetDevice> DeviceList, Options? Options = null)
		{
			if (!DeviceList.Any())
			{
				return;
			}

			List<ITargetDevice> ThrowDevices = new List<ITargetDevice>();
			foreach (ITargetDevice Device in DeviceList)
			{
				// Reset any state if necessary
				DeviceConfigurationCache.Instance.RevertDeviceConfiguration(Device);

				if (Device.IsConnected && !InitialConnectionState[Device])
				{
					Device.Disconnect();
				}

				// Unregister device
				if (ServiceReservations.TryGetValue(Device, out DeviceReservationAutoRenew? Reservation))
				{
					bool DisposeReservation = ServiceReservations.Count(Entry => Entry.Value == Reservation) == 1;

					if (Options != null && Options.bForceDelete)
					{
						Reservation.ForceDelete = true;
					}

					// Dispose first: a kit whose dispose throws stays tracked here and in the pool, and is released again at shutdown
					// @todo: add support for reservation modification on server (partial device release)
					Device.Dispose();
					Reservation.Dispose();

					// Forget the kit; a copy, as readers may hold the old list
					ReservedDevices = ReservedDevices.Except([Device]).ToList();
					ServiceReservations.Remove(Device);
					// Last kit of a shared reservation gone; the keyed remove yields to a concurrent add
					int Remaining = HeldKitsPerReservation.AddOrUpdate(Reservation.ReservationGuid, 0, (Key, HeldKits) => HeldKits - 1);
					if (Remaining <= 0)
					{
						HeldKitsPerReservation.TryRemove(new KeyValuePair<Guid, int>(Reservation.ReservationGuid, Remaining));
					}
					ServiceDeviceInfo.Remove(Device);
					InitialConnectionState.Remove(Device);
				}
				else
				{
					ThrowDevices.Add(Device);
				}
			}

			if (ThrowDevices.Any())
			{
				// If a user explicitly calls a service's release function with an incorrect device, throw this exception
				string ExceptionMessage = "Attempted to release the following devices from a service that did not reserve them!";
				ExceptionMessage += "\n\t" + string.Join("\n\t", ThrowDevices.Select(Device => Device.Name));
				ExceptionMessage += "\nUse DevicePool.Instance.ReleaseDevices to avoid mistakingly releasing devices reserved from a different service";
				throw new AutomationException(ExceptionMessage);
			}
		}

		/// <summary>
		/// Report target device issue to service with given error message
		/// </summary>
		public virtual void ReportDeviceError(string DeviceName, string ErrorMessage)
		{
			// TargetDevice name is not always DeviceData name... need to try to resolve target device names
			ITargetDevice? MatchingDevice = null;
			foreach (ITargetDevice Device in ReservedDevices)
			{
				if (Device.Name.Equals(DeviceName, StringComparison.OrdinalIgnoreCase))
				{
					MatchingDevice = Device;
					break;
				}
			}

			// No Target device, assume this is DeviceData name
			ReportProblem(MatchingDevice == null ? DeviceName : ServiceDeviceInfo[MatchingDevice].Name, ErrorMessage);
		}

		/// <summary>
		/// Report a problem for a kit by its service definition; no target-name resolution
		/// </summary>
		public virtual void ReportDeviceError(DeviceDefinition Definition, string ErrorMessage)
		{
			ReportProblem(Definition.Name, ErrorMessage);
		}

		/// <summary>
		/// Sends the report under the service's kit name and remembers the ones the service accepted
		/// </summary>
		private void ReportProblem(string ServiceDeviceName, string ErrorMessage)
		{
			if (Reservation.ReportDeviceError(DeviceURL, ServiceDeviceName, ErrorMessage))
			{
				AcceptedProblemReports[ServiceDeviceName] = Stopwatch.GetTimestamp();
			}
		}

		/// <summary>
		/// True when the device service accepted a problem report for the kit, by its service name, since the given Stopwatch timestamp
		/// </summary>
		private bool WasProblemReportAccepted(string ServiceDeviceName, long SinceTicks)
			=> AcceptedProblemReports.TryGetValue(ServiceDeviceName, out long ReportedTicks) && ReportedTicks >= SinceTicks;

		/// <summary>
		/// Returns a list of the tags on the device, if any
		/// </summary>
		/// <param name="Device">The device who's tags will be polled</param>
		/// <returns>An array containg all tags on the device</returns>
		public List<string> GetDeviceTags(ITargetDevice Device)
		{
			if (ServiceDeviceInfo.TryGetValue(Device, out DeviceDefinition? Definition))
			{
				return Definition.Tags ?? [];
			}

			return [];
		}

		/// <summary>
		/// Checks if a device has a tag
		/// </summary>
		/// <param name="Device">The device who's tags will be observed</param>
		/// <param name="Tag">Name of the tag to look for</param>
		/// <returns>True if the device has the provided Tag</returns>
		public bool DeviceHasTag(ITargetDevice Device, string Tag)
		{
			return GetDeviceTags(Device).Contains(Tag, StringComparer.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Fetches information about the actively running job
		/// </summary>
		/// <returns>Information of the actively running job</returns>
		/// <exception cref="AutomationException">Throws when calling without the horde environment configured</exception>
		private static GetJobResponse GetJobInfo()
		{
			if (HordeClient == null)
			{
				throw new AutomationException("Failed to retrieve Job info because the horde client was not initialized." +
					"Ensure you're running in a horde environment before calling this function.");
			}

			return HordeClient.GetJobAsync(HordeJobId).Result;
		}

		/// <summary>
		/// Fetches information about the actively running job batch
		/// </summary>
		/// <param name="Job">Job the batch is contained in</param>
		/// <returns>Information of the actively running job batch</returns>
		/// <exception cref="AutomationException">Throws when the Job doesn't contain batches</exception>
		private static GetJobBatchResponse GetBatchInfo(GetJobResponse Job)
		{
			if (Job.Batches == null)
			{
				throw new AutomationException("Failed to retrieve the job's batch info because the batch info was null." +
					$"Ensure the {HordeEnvKeys.JobId} is set to an existing job's id that contains relevant batch info");
			}

			return Job.Batches
				.Where(Batch => Batch.Steps
				.Where(Step => Step.Id == HordeStepId)
				.FirstOrDefault()?.Id == HordeStepId)
				.First();
		}

		/// <summary>
		/// Fetches information about the actively running job step
		/// </summary>
		/// <param name="Batch">Batch the step is contained in</param>
		/// <returns>Information of the actively running job step</returns>
		private static GetJobStepResponse GetStepInfo(GetJobBatchResponse Batch)
		{
			return Batch.Steps.Where(Step => Step.Id == HordeStepId).First();
		}
	}
}