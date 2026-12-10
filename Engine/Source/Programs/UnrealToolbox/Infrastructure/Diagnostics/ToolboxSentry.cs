// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Sentry.Extensibility;
using SentryException = Sentry.Protocol.SentryException;
using Sentry.Protocol.Envelopes;

namespace UnrealToolbox
{
	/// <summary>Process-owned managed diagnostics, independent of Data Router and application DI lifetime.</summary>
	sealed partial class ToolboxSentry : IDisposable
	{
		internal static ToolboxSentry Disabled { get; } = new ToolboxSentry();
		internal static readonly TimeSpan ShutdownBudget = TimeSpan.FromSeconds(2);
		readonly AsyncLocal<Operation?> _current = new AsyncLocal<Operation?>();
		readonly IHub? _hub;
		readonly IDisposable? _sdk;
		readonly SentryOptions? _options;
		readonly bool _tracingEnabled;
		int _disposed;
		int _crashed;

		static partial void AuthorizeRestrictedBuild(ref bool authorized);

		internal static bool IsRestrictedBuild
		{
			get
			{
				bool authorized = false;
				AuthorizeRestrictedBuild(ref authorized);
				return authorized;
			}
		}

		ToolboxSentry()
		{
		}

		internal ToolboxSentry(IHub hub, IDisposable sdk, SentryOptions options)
		{
			_hub = hub;
			_sdk = sdk;
			_options = options;
			_tracingEnabled = options.TracesSampleRate > 0;
		}

		internal static JsonConfig<DeploySettings> LoadDeploymentSettings()
		{
			JsonConfig<DeploySettings> config = new JsonConfig<DeploySettings>(
				FileReference.Combine(new DirectoryReference(AppContext.BaseDirectory), "Deploy.json"));
			if (!config.LoadSettings())
			{
				ReportDiagnostic("Deployment settings unavailable, reporting disabled.");
			}
			return config;
		}

		internal static ToolboxSentry Create(DeploySettings settings)
		{
			try
			{
				SentryOptions? options = CreateOptions(settings.Sentry, settings.Telemetry?.BuildChannel,
					App.GetAppVersion(AppContext.BaseDirectory, null), IsRestrictedBuild,
					ToolboxTelemetryFactory.IsLicenseeFacingBuild());
				return options == null ? Disabled : Initialize(options);
			}
			catch (Exception)
			{
				ReportDiagnostic("Initialization failed, reporting disabled.");
				return Disabled;
			}
		}

		internal static SentryOptions? CreateOptions(SentryDeploySettings? settings, string? channel, string release,
			bool restrictedBuild, bool licenseeFacing)
		{
			if (settings == null || !settings.Enabled || !restrictedBuild || licenseeFacing)
			{
				return null;
			}
			if (!Uri.TryCreate(settings.Dsn, UriKind.Absolute, out Uri? dsn) || dsn.Scheme != Uri.UriSchemeHttps
				|| String.IsNullOrWhiteSpace(dsn.UserInfo) || dsn.UserInfo.Contains(':', StringComparison.Ordinal)
				|| dsn.AbsolutePath.EndsWith("/", StringComparison.Ordinal) || dsn.Query.Length != 0 || dsn.Fragment.Length != 0)
			{
				ReportDiagnostic("Invalid HTTPS DSN, reporting disabled.");
				return null;
			}

			bool validRate = Double.IsFinite(settings.TracesSampleRate) && settings.TracesSampleRate >= 0 && settings.TracesSampleRate <= 1;
			if (!validRate)
			{
				ReportDiagnostic("Invalid trace sample rate, tracing disabled.");
			}
			bool tracingEnabled = settings.TracingEnabled && validRate;
			SentryOptions options = new SentryOptions
			{
				Dsn = settings.Dsn,
				Release = "UnrealToolbox@" + release,
				Environment = String.IsNullOrWhiteSpace(channel) ? "unknown" : channel,
				SendDefaultPii = settings.SendDefaultPii,
				IsEnvironmentUser = settings.SendDefaultPii,
				AutoSessionTracking = true,
				IsGlobalModeEnabled = false,
				TracesSampleRate = tracingEnabled ? settings.TracesSampleRate : 0,
				ProfilesSampleRate = 0,
				EnableLogs = settings.LogsEnabled,
				EnableMetrics = false,
				Debug = false,
				CacheDirectoryPath = null,
				ShutdownTimeout = ShutdownBudget,
				StackTraceMode = StackTraceMode.Enhanced,
			};
			options.DisableDiagnosticSourceIntegration();
			options.DisableSystemDiagnosticsMetricsIntegration();
			options.DisableAppDomainProcessExitFlush();
			options.TracePropagationTargets.Clear();
			options.SetBeforeSend(FilterEvent);
			options.SetBeforeSendFeedback(FilterFeedbackEvent);
			options.SetBeforeSendTransaction(transaction => FilterTransaction(transaction, tracingEnabled));
			if (settings.DryRun)
			{
				options.Transport = new DryRunTransport();
			}
			return options;
		}

		internal static ToolboxSentry Initialize(SentryOptions options)
		{
			IDisposable sdk = SentrySdk.Init(options);
			return new ToolboxSentry(HubAdapter.Instance, sdk, options);
		}

		internal static SentryEvent? FilterEvent(SentryEvent sentryEvent)
		{
			try
			{
				// No HTTP integration is installed. Do not accept manually attached request credentials or bodies.
				sentryEvent.Request = new SentryRequest();
				foreach (string key in sentryEvent.Extra.Keys.ToArray())
				{
					sentryEvent.SetExtra(key, null);
				}
				RemovePromotedExceptionData(sentryEvent);
				// The SDK copies arbitrary Exception.Data into mechanism data. Retain its useful HResult only.
				foreach (SentryException exception in sentryEvent.SentryExceptions ?? Array.Empty<SentryException>())
				{
					if (exception.Mechanism != null)
					{
						foreach (string key in exception.Mechanism.Data.Keys.ToArray())
						{
							// Exception.Data can overwrite the SDK's HResult entry, so retain only its numeric form.
							if (key == "HResult" && exception.Mechanism.Data[key] is string hresult
								&& hresult.Length == 10 && hresult.StartsWith("0x", StringComparison.Ordinal)
								&& hresult.Skip(2).All(Uri.IsHexDigit))
							{
								continue;
							}
							exception.Mechanism.Data.Remove(key);
						}
					}
				}
				return sentryEvent;
			}
			catch (Exception)
			{
				ReportDiagnostic("Error payload policy failed, event dropped.");
				return null;
			}
		}

		static void RemovePromotedExceptionData(SentryEvent sentryEvent)
		{
			if (sentryEvent.Exception == null)
			{
				return;
			}
			Stack<Exception> pending = new Stack<Exception>();
			pending.Push(sentryEvent.Exception);
			while (pending.TryPop(out Exception? exception))
			{
				foreach (string key in exception.Data.Keys.OfType<string>())
				{
					const string TagPrefix = "sentry:tag:";
					const string ContextPrefix = "sentry:context:";
					if (key.StartsWith(TagPrefix, StringComparison.OrdinalIgnoreCase) && key.Length > TagPrefix.Length
						&& exception.Data[key] is string)
					{
						sentryEvent.UnsetTag(key[TagPrefix.Length..]);
					}
					else if (key.StartsWith(ContextPrefix, StringComparison.OrdinalIgnoreCase) && key.Length > ContextPrefix.Length
						&& exception.Data[key] != null)
					{
						sentryEvent.Contexts.Remove(key[ContextPrefix.Length..]);
					}
				}
				if (exception is AggregateException aggregate)
				{
					foreach (Exception inner in aggregate.InnerExceptions)
					{
						pending.Push(inner);
					}
				}
				else if (exception.InnerException != null)
				{
					pending.Push(exception.InnerException);
				}
			}
		}

		internal static SentryTransaction? FilterTransaction(SentryTransaction transaction, bool tracingEnabled)
		{
			try
			{
				if (!tracingEnabled)
				{
					return null;
				}
				transaction.Request = new SentryRequest();
				return transaction;
			}
			catch (Exception)
			{
				ReportDiagnostic("Trace payload policy failed, transaction dropped.");
				return null;
			}
		}

		internal Operation? StartOperation(string name, Operation? parent = null)
		{
			if (!_tracingEnabled || _hub == null || Volatile.Read(ref _disposed) != 0)
			{
				return null;
			}
			try
			{
				ISpan span = parent != null && !parent.Span.IsFinished
					? parent.Span.StartChild(name)
					: _hub.StartTransaction(name, name);
				Operation operation = new Operation(this, span, _current.Value);
				_current.Value = operation;
				return operation;
			}
			catch (Exception)
			{
				ReportDiagnostic("Unable to start operation trace.");
				return null;
			}
		}

		internal Operation? StartChild(string name)
		{
			Operation? parent = _current.Value;
			return parent == null || parent.Span.IsFinished ? null : StartOperation(name, parent);
		}

		internal void CaptureException(Exception exception, string operation, bool terminating = false, IReadOnlyDictionary<string, object>? context = null)
		{
			if (_hub == null || Volatile.Read(ref _disposed) != 0 || (!terminating && exception is OperationCanceledException))
			{
				return;
			}
			if (terminating)
			{
				Interlocked.Exchange(ref _crashed, 1);
				if (_options != null)
				{
					// CLR unhandled callbacks run before Main finally. Reserve its one flush budget for Dispose.
					_options.ShutdownTimeout = TimeSpan.Zero;
				}
			}
			try
			{
				Operation? current = _current.Value;
				_hub.CaptureException(exception, handled: !terminating, terminal: terminating, scope =>
				{
					scope.SetTag("operation", operation);
					if (context != null)
					{
						scope.Contexts[operation] = context;
					}
					if (current != null && !current.Span.IsFinished)
					{
						scope.Span = current.Span;
					}
				});
			}
			catch (Exception)
			{
				ReportDiagnostic("Unable to capture exception.");
			}
		}

		internal void CaptureMessage(string message, string operation, IReadOnlyDictionary<string, object?> context)
		{
			if (_hub == null || Volatile.Read(ref _disposed) != 0)
			{
				return;
			}
			try
			{
				Operation? current = _current.Value;
				_hub.CaptureMessage(message, scope =>
				{
					scope.SetTag("operation", operation);
					scope.Contexts[operation] = context;
					if (current != null && !current.Span.IsFinished)
					{
						scope.Span = current.Span;
					}
				}, SentryLevel.Error);
			}
			catch (Exception)
			{
				ReportDiagnostic("Unable to capture error message.");
			}
		}

		internal bool IsLogEnabled(string category, LogLevel level)
		{
			bool toolbox = category == "UnrealToolbox" || category.StartsWith("UnrealToolbox.", StringComparison.Ordinal);
			return _hub != null && _options?.EnableLogs == true && Volatile.Read(ref _disposed) == 0
				&& level >= (toolbox ? LogLevel.Information : LogLevel.Warning) && level < LogLevel.None
				&& category != "Sentry" && !category.StartsWith("Sentry.", StringComparison.Ordinal);
		}

		internal void CaptureLog(string category, LogEvent source, Exception? exception)
		{
			if (!IsLogEnabled(category, source.Level))
			{
				return;
			}
			try
			{
				KeyValuePair<string, object?>[] properties = source.Properties?.ToArray() ?? Array.Empty<KeyValuePair<string, object?>>();
				// These values can occur in both the structured state and its rendered message.
				if (properties.Any(property => IsCredentialLogProperty(property.Key)))
				{
					return;
				}

				bool command = category == "UnrealToolbox.ToolCatalog"
					&& source.Format == "{ToolName}> Running {FileName} {Arguments}";
				bool extension = category == "UnrealToolbox.ConfiguredToolExtensionProvider";
				if ((category == "UnrealToolbox.ToolCatalog" && source.Format == "{ToolName}> {Line}")
					|| (extension && properties.Any(property => property.Key is "StandardOutput" or "StandardError"))
					|| (category == "UnrealToolbox.ToolExtensionProcessRunner" && source.Format == "Failed to open Tool Extension setup URL {Url}: {Message}"))
				{
					// Child process output stays in the local log, not in the Toolbox log stream.
					return;
				}
				bool extensionFailure = extension && source.Format is
					"Tool Extension {OperationName} failed for {Host} {Kind} {Id}: {Message}"
					or "Tool Extension query failed: {Message}";
				string message = command
					? $"{source.GetProperty("ToolName")}> Running {source.GetProperty("FileName")} [arguments retained in local log]"
					: extensionFailure ? "Tool Extension failed. Process details retained in local log." : source.Message;
				if (exception != null && !command && !extensionFailure)
				{
					message += Environment.NewLine + exception;
				}

				Operation? operation = _current.Value;
				using IDisposable scopeHandle = _hub!.PushScope();
				_hub.ConfigureScope(scope => scope.Span = operation != null && !operation.Span.IsFinished ? operation.Span : null);
				void ConfigureLog(SentryLog log)
				{
					foreach ((string key, object? value) in properties)
					{
						if ((command && key == "Arguments") || (extensionFailure && key == "Message"))
						{
							continue;
						}
						// Do not stringify arbitrary objects or serialize configuration/Exception.Data graphs.
						if (value is string or bool or char or byte or sbyte or short or ushort or int or uint or long or float or double or decimal)
						{
							log.SetAttribute("toolbox." + key, value);
						}
					}
					log.SetAttribute("log.category", category);
					log.SetAttribute("event.id", source.Id.Id);
					if (source.Id.Name != null)
					{
						log.SetAttribute("event.name", source.Id.Name);
					}
					if (_options!.SendDefaultPii)
					{
						log.SetAttribute("user.name", Environment.UserName);
					}
					if (operation != null && !operation.Span.IsFinished)
					{
						log.SetAttribute("toolbox.operation", operation.Span.Operation);
					}
				}

				// No formatting arguments: literal braces in the already-rendered message remain intact.
				switch (source.Level)
				{
					case LogLevel.Information:
						_hub.Logger.LogInfo(ConfigureLog, message);
						break;
					case LogLevel.Warning:
						_hub.Logger.LogWarning(ConfigureLog, message);
						break;
					case LogLevel.Error:
						_hub.Logger.LogError(ConfigureLog, message);
						break;
					case LogLevel.Critical:
						_hub.Logger.LogFatal(ConfigureLog, message);
						break;
				}
			}
			catch (Exception)
			{
				ReportDiagnostic("Unable to forward application log.");
			}
		}

		static bool IsCredentialLogProperty(string key)
		{
			return key.Replace("_", String.Empty, StringComparison.Ordinal).Replace("-", String.Empty, StringComparison.Ordinal).ToUpperInvariant()
				is "AUTHORIZATION" or "COOKIE" or "SETCOOKIE" or "PASSWORD" or "ACCESSTOKEN" or "REFRESHTOKEN" or "CLIENTSECRET" or "APIKEY";
		}

		public void Dispose()
		{
			if (_hub == null || Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}
			Task? shutdown = null;
			try
			{
				_hub.EndSession(Volatile.Read(ref _crashed) != 0 ? SessionEndStatus.Crashed : SessionEndStatus.Exited);
				// Flush without the exited UI context. A stalled transport cannot prevent disposal.
				shutdown = Task.Run(() => _hub.FlushAsync(ShutdownBudget));
				shutdown.WaitAsync(ShutdownBudget).GetAwaiter().GetResult();
			}
			catch (Exception)
			{
				ReportDiagnostic("Shutdown budget exhausted or diagnostics finalization failed.");
				if (shutdown != null)
				{
					_ = shutdown.ContinueWith(task => _ = task.Exception, CancellationToken.None,
						TaskContinuationOptions.OnlyOnFaulted, TaskScheduler.Default);
				}
			}
			finally
			{
				try
				{
					if (_options != null)
					{
						_options.ShutdownTimeout = TimeSpan.Zero;
					}
					_sdk?.Dispose();
				}
				catch (Exception)
				{
					ReportDiagnostic("Unable to dispose diagnostics.");
				}
			}
		}

		static void ReportDiagnostic(string reason)
		{
			try
			{
				Log.Logger.LogWarning("Sentry diagnostics: {Reason}", reason);
			}
			catch (Exception)
			{
				// Reporting failures must never replace an application exception.
			}
		}

		internal sealed class Operation : IDisposable
		{
			readonly ToolboxSentry _owner;
			internal readonly ISpan Span;
			readonly Operation? _previous;
			int _finished;

			internal Operation(ToolboxSentry owner, ISpan span, Operation? previous)
			{
				_owner = owner;
				Span = span;
				_previous = previous;
				Span.Status = SpanStatus.InternalError;
			}

			internal void SetOutcome(string outcome, SpanStatus status = SpanStatus.Ok)
			{
				try
				{
					Span.Status = status;
					SetTag("outcome", outcome);
				}
				catch (Exception)
				{
					ReportDiagnostic("Unable to record trace outcome.");
				}
			}

			internal void SetTag(string key, string value)
			{
				if (key.Length > 64 || value.Length > 128 || !value.All(c => Char.IsLetterOrDigit(c) || c is '-' or '_' or '.' or '/'))
				{
					return;
				}
				try
				{
					Span.SetTag(key, value);
				}
				catch (Exception)
				{
					ReportDiagnostic("Unable to record trace tag.");
				}
			}

			internal void Fail(Exception exception, bool capture = true)
			{
				SetOutcome(exception is OperationCanceledException ? "cancelled" : "failed",
					exception is OperationCanceledException ? SpanStatus.Cancelled : SpanStatus.InternalError);
				if (capture)
				{
					_owner.CaptureException(exception, Span.Operation);
				}
			}

			public void Dispose()
			{
				if (Interlocked.Exchange(ref _finished, 1) != 0)
				{
					return;
				}
				if (_owner._current.Value == this)
				{
					_owner._current.Value = _previous;
				}
				try
				{
					Span.Finish();
				}
				catch (Exception)
				{
					ReportDiagnostic("Unable to finish operation trace.");
				}
			}
		}

		sealed class DryRunTransport : ITransport
		{
			public Task SendEnvelopeAsync(Envelope envelope, CancellationToken cancellationToken = default)
			{
				ReportDiagnostic($"Dry run captured {envelope.Items.Count} envelope items. No network transport is configured.");
				return Task.CompletedTask;
			}
		}
	}
}
