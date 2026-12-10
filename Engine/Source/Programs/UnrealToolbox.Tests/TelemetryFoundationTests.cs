// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class TelemetryFoundationTests
	{
		[Fact]
		public void EventBuilderAddsCommonFields()
		{
			DateTimeOffset timestamp = new(2026, 5, 27, 12, 34, 56, TimeSpan.Zero);
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal", () => timestamp);

			ToolboxTelemetryEvent telemetryEvent = builder.Create(ToolboxTelemetryEventNames.AppProcessStarted);

			Assert.Equal(ToolboxTelemetryEventNames.AppProcessStarted, telemetryEvent.EventName);
			Assert.Equal(ToolboxTelemetrySchema.SchemaVersion, telemetryEvent.SchemaVersion);
			Assert.Equal("session-1", telemetryEvent.TelemetrySessionId);
			Assert.Equal("1.2.3", telemetryEvent.AppVersion);
			Assert.Equal("internal", telemetryEvent.BuildChannel);
			Assert.Equal(timestamp, telemetryEvent.TimestampUtc);
			Assert.Empty(telemetryEvent.Properties);
		}

		[Fact]
		public void EventBuilderNormalizesSessionId()
		{
			ToolboxTelemetryEventBuilder builder = new(" session-1 ", "1.2.3", "internal");

			ToolboxTelemetryEvent telemetryEvent = builder.Create(ToolboxTelemetryEventNames.AppProcessStarted);

			Assert.Equal("session-1", builder.SessionId);
			Assert.Equal("session-1", telemetryEvent.TelemetrySessionId);
		}

		[Fact]
		public void EventBuilderRedactsUnsafeCommonFields()
		{
			ToolboxTelemetryEventBuilder builder = new("session-1", @"C:\Users\someone\build", "https://example.invalid/channel", () => DateTimeOffset.UtcNow);

			ToolboxTelemetryEvent telemetryEvent = builder.Create(ToolboxTelemetryEventNames.AppProcessStarted);

			Assert.Equal("unknown", telemetryEvent.AppVersion);
			Assert.Equal("unknown", telemetryEvent.BuildChannel);
		}

		[Fact]
		public void EventBuilderRejectsInvalidEventNames()
		{
			ToolboxTelemetryEventBuilder builder = new("session-1", "1.2.3", "internal");

			Assert.Throws<ArgumentException>(() => builder.Create("Toolbox.AppStarted;Bad"));
			Assert.Throws<ArgumentException>(() => builder.Create("Other.AppStarted"));
		}

		[Fact]
		public void AiActionBuilderAndDefensiveSinkKeepOnlyApprovedActionFields()
		{
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			Dictionary<string, object?> properties = new Dictionary<string, object?>
			{
				["toolId"] = "external-codex",
				["action"] = "switchProvider",
				["outcome"] = "unverified",
				["durationMs"] = 12L,
				["sourceKind"] = "external",
				["reason"] = "private-token",
				["exitCode"] = 10,
				["requestedProvider"] = "private-provider",
				["endpoint"] = "https://private.invalid/token=secret",
			};

			ToolboxTelemetryEvent constructed = builder.Create(ToolboxTelemetryEventNames.AiToolActionCompleted, properties);
			ToolboxTelemetryEvent defensive = ToolboxTelemetryRedactor.RedactEvent(constructed with { Properties = properties });

			string[] expected = { "action", "durationMs", "outcome", "toolId" };
			Assert.Equal(expected, constructed.Properties.Keys.Order(StringComparer.Ordinal));
			Assert.Equal(expected, defensive.Properties.Keys.Order(StringComparer.Ordinal));
			Assert.Equal("switchProvider", defensive.Properties["action"]);
			Assert.Equal("unverified", defensive.Properties["outcome"]);
			Assert.Equal(12L, defensive.Properties["durationMs"]);
		}

		[Theory]
		[InlineData("private-token", "installHost", "confirmed", 0)]
		[InlineData("external-codex", "private-token", "confirmed", 0)]
		[InlineData("external-codex", "installHost", "private-token", 0)]
		[InlineData("external-codex", "installHost", "confirmed", -1)]
		[InlineData(" external-codex ", "installHost", "confirmed", 0)]
		[InlineData("external-codex", "InstallHost", "confirmed", 0)]
		public void AiActionBuilderRefusesUnapprovedValues(string toolId, string action, string outcome, long durationMs)
		{
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");

			Assert.Null(builder.CreateAiToolActionCompleted(toolId, action, outcome, durationMs));
		}

		[Fact]
		public void AiActionMeasurementsRejectUnsafeShapesAndRetainExistingDeliveryCounters()
		{
			object?[] rejected = { null, true, -1, -0.1, Double.NaN, Double.PositiveInfinity, Single.NegativeInfinity, "0", new IOException("private-secret") };
			foreach (object? value in rejected)
			{
				IReadOnlyDictionary<string, object?> filtered = ToolboxTelemetryRedactor.RedactEventProperties(ToolboxTelemetryEventNames.AiToolActionCompleted,
					new Dictionary<string, object?> { ["durationMs"] = value });
				Assert.Empty(filtered);
			}

			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder("session-1", "1.2.3", "internal");
			ToolboxTelemetryEvent? telemetryEvent = builder.CreateAiToolActionCompleted("external-codex", "installHost", "confirmed", 0);
			Assert.NotNull(telemetryEvent);
			Dictionary<string, object?> properties = new Dictionary<string, object?>(telemetryEvent.Properties)
			{
				["droppedEventCount"] = 2L,
				["deliveryFailureCount"] = 3L,
			};

			ToolboxTelemetryEvent filteredEvent = ToolboxTelemetryRedactor.RedactEvent(telemetryEvent with { Properties = properties });
			IReadOnlyDictionary<string, object?> enriched = ToolboxTelemetryRedactor.RedactProperties(filteredEvent.Properties);

			Assert.Equal(6, enriched.Count);
			Assert.Equal("installHost", enriched["action"]);
			Assert.Equal("confirmed", enriched["outcome"]);
			Assert.Equal(2L, enriched["droppedEventCount"]);
			Assert.Equal(3L, enriched["deliveryFailureCount"]);
		}

		[Theory]
		[InlineData("action", "requested-provider")]
		[InlineData("action", "InstallHost")]
		[InlineData("outcome", "secret-safe-identifier")]
		[InlineData("outcome", "confirmed ")]
		public void GeneralRedactorDoesNotAllowArbitraryAiActionStrings(string name, string value)
		{
			Assert.Empty(ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?> { [name] = value }));
		}

		[Fact]
		public void RedactorKeepsOnlyApprovedStringPayloads()
		{
			Dictionary<string, object?> properties = new()
			{
				["sourceKind"] = "horde",
				["toolId"] = "unreal-toolbox",
				["deploymentId"] = @"C:\Users\someone\tool",
				["rawException"] = "System.Exception: token=secret",
				["durationMs"] = 123,
				["installedToolCount"] = 2,
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal("horde", redactedProperties["sourceKind"]);
			Assert.Equal("unreal-toolbox", redactedProperties["toolId"]);
			Assert.Equal(123, redactedProperties["durationMs"]);
			Assert.Equal(2, redactedProperties["installedToolCount"]);
			Assert.False(redactedProperties.ContainsKey("deploymentId"));
			Assert.False(redactedProperties.ContainsKey("rawException"));
		}

		[Theory]
		[InlineData("availableContextCount")]
		[InlineData("discoveredContextCount")]
		[InlineData("providerCount")]
		[InlineData("returnedContextCount")]
		[InlineData("returnedProfileCount")]
		[InlineData("timedOutProviderCount")]
		public void WorkspaceMeasurementFieldsAcceptCountsButRejectIdentityStrings(string property)
		{
			Assert.Equal(3, ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?> { [property] = 3 })[property]);
			Assert.Empty(ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?> { [property] = "private-workspace" }));
		}

		[Fact]
		public void RedactorFiltersIdentifierLists()
		{
			Dictionary<string, object?> properties = new()
			{
				["enabledPlugins"] = new[] { "Tools", "GitHubMarketplace", @"C:\Users\someone", "User Name" },
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			List<string> enabledPlugins = Assert.IsType<List<string>>(redactedProperties["enabledPlugins"]);
			string[] expected = ["Tools", "GitHubMarketplace"];
			Assert.Equal(expected, actual: enabledPlugins);
		}

		[Theory]
		[InlineData("MsiBusy", "msiBusy")]
		[InlineData("DependencyBlocked", "dependencyBlocked")]
		[InlineData("Io", "io")]
		public void RedactorConvertsEnumsToTelemetryStrings(string errorKind, string expectedErrorKind)
		{
			Dictionary<string, object?> properties = new()
			{
				["sourceKind"] = ToolboxTelemetrySourceKind.UnrealGameSync,
				["errorKind"] = Enum.Parse<ToolboxTelemetryErrorKind>(errorKind),
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal("unrealGameSync", redactedProperties["sourceKind"]);
			Assert.Equal(expectedErrorKind, redactedProperties["errorKind"]);
		}

		[Theory]
		[InlineData("Preparation", "preparation")]
		[InlineData("PayloadAcquisition", "payloadAcquisition")]
		[InlineData("DeploymentApplication", "deploymentApplication")]
		[InlineData("StatePersistence", "statePersistence")]
		[InlineData("CleanupRequest", "cleanupRequest")]
		public void RedactorPreservesBoundedFailureStagesAcrossRepeatedRedaction(string stageName, string expectedStage)
		{
			IReadOnlyDictionary<string, object?> firstPass = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["failureStage"] = Enum.Parse<ToolboxTelemetryFailureStage>(stageName),
			});
			IReadOnlyDictionary<string, object?> secondPass = ToolboxTelemetryRedactor.RedactProperties(firstPass);

			Assert.Equal(expectedStage, firstPass["failureStage"]);
			Assert.Equal(expectedStage, secondPass["failureStage"]);
			Assert.Single(secondPass);
		}

		[Theory]
		[InlineData(null)]
		[InlineData(0)]
		[InlineData("0")]
		[InlineData("")]
		[InlineData("StatePersistence")]
		[InlineData(" statePersistence ")]
		[InlineData("unknown")]
		[InlineData("backgroundDeletion")]
		[InlineData(@"C:\Users\someone\tool")]
		[InlineData("https://example.invalid/token=secret")]
		public void RedactorRejectsUnapprovedFailureStages(object? stage)
		{
			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["failureStage"] = stage,
			});

			Assert.Empty(redactedProperties);
		}

		[Fact]
		public void RedactorRejectsFailureStageObjectsAndUnrelatedOrUndefinedEnums()
		{
			object[] unsafeStages =
			{
				new IOException("state write failed at C:\\Users\\someone\\tool"),
				ToolboxTelemetryErrorKind.Permission,
				(ToolboxTelemetryFailureStage)Int32.MaxValue,
			};
			foreach (object stage in unsafeStages)
			{
				IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
				{
					["failureStage"] = stage,
				});

				Assert.Empty(redactedProperties);
			}
		}

		[Fact]
		public void RedactorKeepsOnlySafeToolExtensionPayloads()
		{
			Dictionary<string, object?> properties = new()
			{
				["extensionHost"] = "sampleHost",
				["extensionKind"] = "package",
				["extensionPolicy"] = "recommended",
				["extensionManagement"] = "install",
				["extensionActionKind"] = ToolboxTelemetryToolExtensionAction.ReinstallExtension,
				["extensionId"] = "publisher.extension",
				["extensionVersion"] = "1.2.3",
				["exitCode"] = 17,
				["returnedExtensionCount"] = 3,
				["usedCachedResult"] = true,
				["unsafeExtensionHost"] = "sampleHost",
				["extensionPath"] = @"C:\Users\someone\extension.package",
				["sourceUrl"] = "https://example.invalid/catalog?token=secret",
				["commandOutput"] = "secret process output",
				["exceptionMessage"] = "secret exception text",
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal("sampleHost", redactedProperties["extensionHost"]);
			Assert.Equal("package", redactedProperties["extensionKind"]);
			Assert.Equal("recommended", redactedProperties["extensionPolicy"]);
			Assert.Equal("install", redactedProperties["extensionManagement"]);
			Assert.Equal("reinstallExtension", redactedProperties["extensionActionKind"]);
			Assert.Equal("publisher.extension", redactedProperties["extensionId"]);
			Assert.Equal("1.2.3", redactedProperties["extensionVersion"]);
			Assert.Equal(17, redactedProperties["exitCode"]);
			Assert.Equal(3, redactedProperties["returnedExtensionCount"]);
			Assert.Equal(true, redactedProperties["usedCachedResult"]);
			Assert.False(redactedProperties.ContainsKey("unsafeExtensionHost"));
			Assert.False(redactedProperties.ContainsKey("extensionPath"));
			Assert.False(redactedProperties.ContainsKey("sourceUrl"));
			Assert.False(redactedProperties.ContainsKey("commandOutput"));
			Assert.False(redactedProperties.ContainsKey("exceptionMessage"));
		}

		[Fact]
		public void RedactorDropsUnsafeToolExtensionValues()
		{
			Dictionary<string, object?> properties = new()
			{
				["extensionHost"] = "Sample Host",
				["extensionKind"] = "https://example.invalid/kind",
				["extensionPolicy"] = @"C:\policy",
				["extensionManagement"] = "install now",
				["extensionId"] = "publisher/extension",
				["extensionVersion"] = "user@host",
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Empty(redactedProperties);
		}

		[Fact]
		public void RedactorDropsScalarPropertiesWithUnlistedNames()
		{
			Dictionary<string, object?> properties = new()
			{
				["durationMs"] = 123,
				["success"] = true,
				["pid"] = 4567,
				["isAdmin"] = true,
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal(123, redactedProperties["durationMs"]);
			Assert.Equal(true, redactedProperties["success"]);
			Assert.False(redactedProperties.ContainsKey("pid"));
			Assert.False(redactedProperties.ContainsKey("isAdmin"));
		}

		[Fact]
		public void RedactorKeepsReviewedRolloutHealthFieldsWithoutAllowingUnsafeValues()
		{
			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["isAuthoritative"] = false,
				["previousSessionEndedCleanly"] = true,
				["previousTelemetrySessionId"] = "0123456789abcdef0123456789abcdef",
				["deliveryFailureCount"] = 2,
				["droppedEventCount"] = 3,
				["sourceKind"] = ToolboxTelemetrySourceKind.External,
				["sourceUrl"] = "https://example.invalid/token=secret",
				["deliveryFailureDetails"] = @"C:\Users\someone\secret.txt",
			});

			Assert.Equal(false, redactedProperties["isAuthoritative"]);
			Assert.Equal(true, redactedProperties["previousSessionEndedCleanly"]);
			Assert.Equal("0123456789abcdef0123456789abcdef", redactedProperties["previousTelemetrySessionId"]);
			Assert.Equal(2, redactedProperties["deliveryFailureCount"]);
			Assert.Equal(3, redactedProperties["droppedEventCount"]);
			Assert.Equal("external", redactedProperties["sourceKind"]);
			Assert.False(redactedProperties.ContainsKey("sourceUrl"));
			Assert.False(redactedProperties.ContainsKey("deliveryFailureDetails"));
		}

		[Theory]
		[InlineData("https://example.invalid/session")]
		[InlineData(@"C:\Users\someone\session.txt")]
		[InlineData("someone@example.invalid")]
		public void RedactorRejectsUnsafePreviousTelemetrySessionIdentifiers(string previousSessionId)
		{
			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["previousTelemetrySessionId"] = previousSessionId,
			});

			Assert.False(redactedProperties.ContainsKey("previousTelemetrySessionId"));
		}

		[Fact]
		public void TelemetryRedactorRetainsUsesCustomManagedRootBoolean()
		{
			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["usesCustomManagedRoot"] = true,
			});

			Assert.Equal(true, redactedProperties["usesCustomManagedRoot"]);
		}

		[Fact]
		public void TelemetryRedactorRejectsManagedRootPathDriveAndShareProperties()
		{
			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(new Dictionary<string, object?>
			{
				["usesCustomManagedRoot"] = false,
				["managedToolsRoot"] = @"C:\Users\someone\Tools",
				["normalizedManagedRoot"] = @"C:\Users\someone\Tools",
				["managedRootPath"] = @"C:\Users\someone\Tools",
				["managedRootDrive"] = "C:",
				["managedRootShare"] = @"\\server\share",
			});

			Assert.Equal(false, redactedProperties["usesCustomManagedRoot"]);
			Assert.False(redactedProperties.ContainsKey("managedToolsRoot"));
			Assert.False(redactedProperties.ContainsKey("normalizedManagedRoot"));
			Assert.False(redactedProperties.ContainsKey("managedRootPath"));
			Assert.False(redactedProperties.ContainsKey("managedRootDrive"));
			Assert.False(redactedProperties.ContainsKey("managedRootShare"));
		}

		[Fact]
		public void RedactorDropsValuesWithUnapprovedRuntimeShapes()
		{
			Dictionary<string, object?> properties = new()
			{
				["durationMs"] = @"C:\Users\someone",
				["success"] = new InvalidOperationException("token=secret"),
				["returnedToolCount"] = new[] { "one", "two" },
				["sourceKind"] = new Uri("https://example.invalid/source"),
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Empty(redactedProperties);
		}

		[Fact]
		public void RedactorDropsEnumPropertiesWithUnlistedNames()
		{
			Dictionary<string, object?> properties = new()
			{
				["sourceKind"] = ToolboxTelemetrySourceKind.Horde,
				["userKind"] = ToolboxTelemetrySourceKind.Horde,
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal("horde", redactedProperties["sourceKind"]);
			Assert.False(redactedProperties.ContainsKey("userKind"));
		}

		[Fact]
		public void RedactorDropsNonFiniteFloatingPointValues()
		{
			Dictionary<string, object?> properties = new()
			{
				["durationMs"] = float.NaN,
				["returnedToolCount"] = double.PositiveInfinity,
				["uptimeSeconds"] = 12.5,
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.False(redactedProperties.ContainsKey("durationMs"));
			Assert.False(redactedProperties.ContainsKey("returnedToolCount"));
			Assert.Equal(12.5, Assert.IsType<double>(redactedProperties["uptimeSeconds"]));
		}

		[Fact]
		public void RedactorKeepsPendingUpdateStateNamedForShutdownBoundary()
		{
			Dictionary<string, object?> properties = new()
			{
				["pendingUpdateOnClose"] = true,
				["pendingUpdateApplied"] = true,
			};

			IReadOnlyDictionary<string, object?> redactedProperties = ToolboxTelemetryRedactor.RedactProperties(properties);

			Assert.Equal(true, redactedProperties["pendingUpdateOnClose"]);
			Assert.False(redactedProperties.ContainsKey("pendingUpdateApplied"));
		}

		[Fact]
		public void NullTelemetryNeverThrowsOrBlocks()
		{
			NullToolboxTelemetry telemetry = new("session-1");
			ToolboxTelemetryEventBuilder builder = new(telemetry.SessionId, "1.2.3", "internal");
			ToolboxTelemetryEvent telemetryEvent = builder.Create(ToolboxTelemetryEventNames.AppProcessStarted);

			telemetry.Record(telemetryEvent);
			Task flushTask = telemetry.FlushAsync(TimeSpan.FromSeconds(1), CancellationToken.None);

			Assert.True(flushTask.IsCompletedSuccessfully);
		}

		[Fact]
		public void SessionIdsAreRandomNormalizedIdentifiers()
		{
			string firstSessionId = ToolboxTelemetrySession.CreateSessionId();
			string secondSessionId = ToolboxTelemetrySession.CreateSessionId();

			Assert.NotEqual(firstSessionId, secondSessionId);
			Assert.True(ToolboxTelemetryRedactor.IsSafeIdentifier(firstSessionId));
			Assert.True(ToolboxTelemetryRedactor.IsSafeIdentifier(secondSessionId));
			Assert.Equal(32, firstSessionId.Length);
			Assert.Equal(32, secondSessionId.Length);
		}

		[Fact]
		public void SessionStateDistinguishesFirstRunAbnormalTerminationAndCleanRestart()
		{
			string dataDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(SessionStateDistinguishesFirstRunAbnormalTerminationAndCleanRestart), Guid.NewGuid().ToString("N"));
			LoggingToolboxTelemetry firstTelemetry = new LoggingToolboxTelemetry("0123456789abcdef0123456789abcdef", NullLogger<LoggingToolboxTelemetry>.Instance);
			LoggingToolboxTelemetry recoveredTelemetry = new LoggingToolboxTelemetry("fedcba9876543210fedcba9876543210", NullLogger<LoggingToolboxTelemetry>.Instance);
			try
			{
				ToolboxTelemetrySessionState firstSession = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);
				Assert.Null(firstSession.Start(firstTelemetry));
				Assert.Null(firstSession.PreviousTelemetrySessionId);

				ToolboxTelemetrySessionState recoveredSession = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);
				Assert.Equal(false, recoveredSession.Start(recoveredTelemetry));
				Assert.Equal(firstTelemetry.SessionId, recoveredSession.PreviousTelemetrySessionId);
				recoveredSession.Complete();

				ToolboxTelemetrySessionState cleanRestart = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);
				Assert.Equal(true, cleanRestart.Start(firstTelemetry));
				Assert.Null(cleanRestart.PreviousTelemetrySessionId);
				cleanRestart.Complete();
			}
			finally
			{
				if (Directory.Exists(dataDirectory))
				{
					Directory.Delete(dataDirectory, recursive: true);
				}
			}
		}

		[Fact]
		public void SessionStateDoesNotExposeMalformedPreviousTelemetrySessionIdentifier()
		{
			string dataDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(SessionStateDoesNotExposeMalformedPreviousTelemetrySessionIdentifier), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(dataDirectory);
			File.WriteAllText(Path.Combine(dataDirectory, "TelemetrySession.state"), "not-a-session-id");
			try
			{
				LoggingToolboxTelemetry telemetry = new LoggingToolboxTelemetry("0123456789abcdef0123456789abcdef", NullLogger<LoggingToolboxTelemetry>.Instance);
				ToolboxTelemetrySessionState session = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);

				Assert.Equal(false, session.Start(telemetry));
				Assert.Null(session.PreviousTelemetrySessionId);
				session.Complete();
			}
			finally
			{
				Directory.Delete(dataDirectory, recursive: true);
			}
		}

		[Fact]
		public void SessionStateRecoversInterruptedTransactionalWrite()
		{
			string dataDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(SessionStateRecoversInterruptedTransactionalWrite), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(dataDirectory);
			const string PreviousSessionId = "0123456789abcdef0123456789abcdef";
			File.WriteAllText(Path.Combine(dataDirectory, "TelemetrySession.state.incoming"), PreviousSessionId);
			try
			{
				LoggingToolboxTelemetry telemetry = new LoggingToolboxTelemetry("fedcba9876543210fedcba9876543210", NullLogger<LoggingToolboxTelemetry>.Instance);
				ToolboxTelemetrySessionState session = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);

				Assert.Equal(false, session.Start(telemetry));
				Assert.Equal(PreviousSessionId, session.PreviousTelemetrySessionId);
				Assert.Equal(telemetry.SessionId, File.ReadAllText(Path.Combine(dataDirectory, "TelemetrySession.state")));
				session.Complete();
				Assert.Equal("clean", File.ReadAllText(Path.Combine(dataDirectory, "TelemetrySession.state")));
			}
			finally
			{
				Directory.Delete(dataDirectory, recursive: true);
			}
		}

		[Fact]
		public void DisabledTelemetryNeverCreatesPersistentSessionState()
		{
			string dataDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(DisabledTelemetryNeverCreatesPersistentSessionState), Guid.NewGuid().ToString("N"));
			ToolboxTelemetrySessionState session = new ToolboxTelemetrySessionState(dataDirectory, NullLogger.Instance);

			Assert.Null(session.Start(new NullToolboxTelemetry("session-1")));
			session.Complete();
			Assert.False(Directory.Exists(dataDirectory));
		}

		[Fact]
		public void SessionStateStorageFailureDoesNotBlockStartup()
		{
			string rootDirectory = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(SessionStateStorageFailureDoesNotBlockStartup), Guid.NewGuid().ToString("N"));
			Directory.CreateDirectory(rootDirectory);
			string blockedDirectory = Path.Combine(rootDirectory, "blocked");
			File.WriteAllText(blockedDirectory, "existing file");
			try
			{
				LoggingToolboxTelemetry telemetry = new LoggingToolboxTelemetry("session-1", NullLogger<LoggingToolboxTelemetry>.Instance);
				ToolboxTelemetrySessionState session = new ToolboxTelemetrySessionState(blockedDirectory, NullLogger.Instance);

				Assert.Null(session.Start(telemetry));
				session.Complete();
				Assert.Equal("existing file", File.ReadAllText(blockedDirectory));
			}
			finally
			{
				Directory.Delete(rootDirectory, recursive: true);
			}
		}
	}
}
