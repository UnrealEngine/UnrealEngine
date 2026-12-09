// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// UBA Cloud's AWS provider: spot helpers from the launch template that `-Mode=UbaCloud -Setup` created (the baked
	/// helper image, IMDSv2, no instance profile, terminate on shutdown, the security group that admits only this
	/// workstation), started with RunInstances and per-session user data (agent port, crypto key, idle and dead-man limits),
	/// tagged uba-cloud:install / uba-cloud:session / uba-cloud:expires, found with DescribeInstances, removed with
	/// TerminateInstances. EC2 and STS Query APIs signed with SigV4 (no AWS SDK). Endpoint override (Endpoint=) is for the
	/// API fakes.
	/// </summary>
	sealed class UbaCloudAwsProvider : IUbaCloudProvider
	{
		const string Ec2Version = "2016-11-15";
		const string StsVersion = "2011-06-15";

		readonly UbaCloudConfig _config;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };
		readonly string _sessionId = Guid.NewGuid().ToString("N")[..12];
		UbaCloudAwsCredentials? _credentials;

		public UbaCloudAwsProvider(UbaCloudConfig config, ILogger logger)
		{
			_config = config;
			_logger = logger;
		}

		/// <inheritdoc/>
		public string Name => "Aws";

		string Ec2Endpoint => !String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint : $"https://ec2.{_config.Region}.amazonaws.com/";
		string StsEndpoint => !String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint : $"https://sts.{_config.Region}.amazonaws.com/";

		/// <inheritdoc/>
		public async Task<(bool Ok, string Reason)> InitAsync(CancellationToken cancellationToken)
		{
			// threat model T14: the endpoint override exists for local API fakes only; never send signed calls elsewhere
			if (!String.IsNullOrEmpty(_config.Endpoint) && !(Uri.TryCreate(_config.Endpoint, UriKind.Absolute, out Uri? endpoint) && endpoint.IsLoopback))
			{
				return (false, $"Endpoint={_config.Endpoint} is not a loopback address (the override is for local API fakes only)");
			}
			if (String.IsNullOrEmpty(_config.LaunchTemplate))
			{
				return (false, $"no LaunchTemplate in [{_config.Section}]: run `RunUBT.bat -Mode=UbaCloud -Setup -Provider=Aws` first");
			}
			_credentials = await UbaCloudCredentials.ResolveAwsAsync(_config.Profile, _config.InstallId, UbaCloudCredentials.DefaultStore(), _logger, cancellationToken: cancellationToken);
			if (_credentials == null)
			{
				return (false, "no AWS credentials");
			}
			(int status, string body) = await AwsSigV4.PostAsync(_http, StsEndpoint, _config.Region, "sts",
				[new("Action", "GetCallerIdentity"), new("Version", StsVersion)], _credentials, cancellationToken);
			if (status != 200)
			{
				return (false, $"STS GetCallerIdentity failed ({status}): {FirstError(body)}");
			}
			string arn = XDocument.Parse(body).Descendants().FirstOrDefault(e => e.Name.LocalName == "Arn")?.Value ?? String.Empty;
			if (UbaCloudCredentials.IsRootArn(arn))
			{
				return (false, "refusing the account's root credentials: create an IAM user or role (or use SSO) for UBA Cloud");
			}
			_logger.LogInformation("UbaCloud: AWS identity {Arn} ({Credentials})", arn, _credentials);
			return (true, "ok");
		}

		async Task<(int Status, string Body)> Ec2Async(List<KeyValuePair<string, string>> parameters, CancellationToken cancellationToken)
		{
			parameters.Add(new("Version", Ec2Version));
			await EnsureFreshCredentialsAsync(cancellationToken);
			(int status, string body) = await AwsSigV4.PostAsync(_http, Ec2Endpoint, _config.Region, "ec2", parameters, _credentials!, cancellationToken);
			string error = status is 400 or 401 or 403 ? FirstError(body) : String.Empty;
			if (error.StartsWith("ExpiredToken", StringComparison.Ordinal) || error.StartsWith("RequestExpired", StringComparison.Ordinal) || error.StartsWith("AuthFailure", StringComparison.Ordinal))
			{
				// R5: SSO/STS credentials expired between the check and the call: resolve them again once and retry
				if (await EnsureFreshCredentialsAsync(cancellationToken, force: true))
				{
					(status, body) = await AwsSigV4.PostAsync(_http, Ec2Endpoint, _config.Region, "ec2", parameters, _credentials!, cancellationToken);
				}
			}
			return (status, body);
		}

		/// <summary>
		/// R5 (UbaCloudAwsProvider.cs:60): SSO and STS credentials expire (about an hour). They were resolved once, so after
		/// that refresh, launch and the final TerminateInstances failed and every helper kept billing until its dead-man timer.
		/// Credentials with an Expiration are resolved again 10 minutes before it (static keys have none). True when new
		/// credentials were obtained.
		/// </summary>
		async Task<bool> EnsureFreshCredentialsAsync(CancellationToken cancellationToken, bool force = false)
		{
			UbaCloudAwsCredentials? current = _credentials;
			if (current == null || (!force && (current.Expiration == null || current.Expiration.Value - DateTimeOffset.UtcNow > TimeSpan.FromMinutes(10))))
			{
				return false;
			}
			try
			{
				UbaCloudAwsCredentials? fresh = await UbaCloudCredentials.ResolveAwsAsync(_config.Profile, _config.InstallId, UbaCloudCredentials.DefaultStore(), _logger, cancellationToken: cancellationToken);
				if (fresh != null)
				{
					_credentials = fresh;
					return true;
				}
			}
			catch (Exception ex) when (ex is InvalidOperationException || ex is System.ComponentModel.Win32Exception || ex is OperationCanceledException || ex is HttpRequestException)
			{
				_logger.LogWarning("UbaCloud: AWS credential refresh failed ({Message})", UbaCloudRedactor.Redact(ex.Message));
			}
			return false;
		}

		static string FirstError(string body)
		{
			try
			{
				XDocument doc = XDocument.Parse(body);
				string? code = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Code")?.Value;
				string? message = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Message")?.Value;
				return $"{code}: {message}";
			}
			catch (System.Xml.XmlException)
			{
				return body.Length > 200 ? body[..200] : body;
			}
		}

		/// <summary>The helper's cloud-init user data: start the agent under Wine with the session key, end the VM after the
		/// session limit even if this workstation dies. Exposed for the tests (the key appears nowhere else).</summary>
		public static string UserData(UbaCloudConfig config, UbaCloudSecret crypto) => String.Join("\n",
			"#!/bin/bash",
			$"shutdown -h +{config.MaxSessionMinutes}",
			$"/opt/uba/start-agent.sh --port {config.HelperPort} --maxidle {config.MaxIdleSeconds} --crypto {crypto.Reveal()}",
			"");

		/// <inheritdoc/>
		public async Task<int> SweepOrphansAsync(CancellationToken cancellationToken)
		{
			List<UbaCloudHelper> found = await DescribeAsync([
				new("Filter.1.Name", "tag:uba-cloud:install"), new("Filter.1.Value.1", _config.InstallId),
				new("Filter.2.Name", "instance-state-name"), new("Filter.2.Value.1", "pending"), new("Filter.2.Value.2", "running")], cancellationToken);
			List<UbaCloudHelper> expired = found.Where(h => h.ExpiresUtc != null && h.ExpiresUtc < DateTime.UtcNow).ToList();
			if (expired.Count > 0)
			{
				await TerminateAsync(expired, cancellationToken);
			}
			return expired.Count;
		}

		/// <inheritdoc/>
		public async Task<IReadOnlyList<UbaCloudHelper>> LaunchAsync(int count, UbaCloudSecret sessionCrypto, CancellationToken cancellationToken)
		{
			string expires = DateTime.UtcNow.AddMinutes(_config.MaxSessionMinutes + 10).ToString("o", CultureInfo.InvariantCulture);
			string userData = Convert.ToBase64String(Encoding.UTF8.GetBytes(UserData(_config, sessionCrypto)));
			UbaCloudRedactor.Register(userData);
			foreach (string type in _config.InstanceTypes)
			{
				List<KeyValuePair<string, string>> p = [
					new("Action", "RunInstances"), new("MinCount", "1"), new("MaxCount", count.ToString(CultureInfo.InvariantCulture)),
					new("InstanceType", type), new("UserData", userData),
					new("LaunchTemplate.LaunchTemplateName", _config.LaunchTemplate), new("LaunchTemplate.Version", "$Latest"),
					new("TagSpecification.1.ResourceType", "instance"),
					new("TagSpecification.1.Tag.1.Key", "uba-cloud:install"), new("TagSpecification.1.Tag.1.Value", _config.InstallId),
					new("TagSpecification.1.Tag.2.Key", "uba-cloud:session"), new("TagSpecification.1.Tag.2.Value", _sessionId),
					new("TagSpecification.1.Tag.3.Key", "uba-cloud:expires"), new("TagSpecification.1.Tag.3.Value", expires),
					new("InstanceInitiatedShutdownBehavior", "terminate")];
				if (!_config.AllowOnDemand)
				{
					p.Add(new("InstanceMarketOptions.MarketType", "spot"));
					p.Add(new("InstanceMarketOptions.SpotOptions.SpotInstanceType", "one-time"));
					p.Add(new("InstanceMarketOptions.SpotOptions.InstanceInterruptionBehavior", "terminate"));
				}
				(int status, string body) = await Ec2Async(p, cancellationToken);
				if (status == 200)
				{
					return ParseInstances(XDocument.Parse(body), type);
				}
				string error = FirstError(body);
				if (error.StartsWith("InsufficientInstanceCapacity", StringComparison.Ordinal) || error.StartsWith("SpotMaxPriceTooLow", StringComparison.Ordinal)
					|| error.StartsWith("Unsupported", StringComparison.Ordinal))
				{
					_logger.LogInformation("UbaCloud: no {Type} capacity ({Error}); trying the next type", type, error);
					continue;
				}
				_logger.LogInformation("UbaCloud: RunInstances failed ({Status}): {Error}", status, error);
				break;
			}
			return [];
		}

		List<UbaCloudHelper> ParseInstances(XDocument doc, string? kind)
		{
			List<UbaCloudHelper> result = [];
			foreach (XElement item in doc.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "instanceId")))
			{
				string Get(string name) => item.Elements().FirstOrDefault(e => e.Name.LocalName == name)?.Value ?? String.Empty;
				string state = item.Elements().FirstOrDefault(e => e.Name.LocalName == "instanceState")?.Elements().FirstOrDefault(e => e.Name.LocalName == "name")?.Value ?? "pending";
				string? expires = item.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "key" && c.Value == "uba-cloud:expires"))
					.Select(e => e.Elements().FirstOrDefault(c => c.Name.LocalName == "value")?.Value).FirstOrDefault();
				string cores = item.Descendants().FirstOrDefault(e => e.Name.LocalName == "coreCount")?.Value ?? String.Empty;
				string threads = item.Descendants().FirstOrDefault(e => e.Name.LocalName == "threadsPerCore")?.Value ?? "2";
				int vcpus = Int32.TryParse(cores, out int c) && Int32.TryParse(threads, out int t) ? c * t : _config.CoresPerHelper;
				string ip = Get("ipAddress");
				result.Add(new UbaCloudHelper
				{
					Id = Get("instanceId"),
					Kind = kind ?? Get("instanceType"),
					Cores = vcpus,
					Address = String.IsNullOrEmpty(ip) ? null : ip,
					Port = _config.HelperPort,
					State = state switch { "running" => UbaCloudHelperState.Running, "pending" => UbaCloudHelperState.Pending, _ => UbaCloudHelperState.Terminated },
					ExpiresUtc = DateTime.TryParse(expires, CultureInfo.InvariantCulture, DateTimeStyles.AdjustToUniversal | DateTimeStyles.AssumeUniversal, out DateTime e) ? e : null,
				});
			}
			return result;
		}

		async Task<List<UbaCloudHelper>> DescribeAsync(List<KeyValuePair<string, string>> filters, CancellationToken cancellationToken)
		{
			filters.Insert(0, new("Action", "DescribeInstances"));
			(int status, string body) = await Ec2Async(filters, cancellationToken);
			if (status != 200)
			{
				_logger.LogInformation("UbaCloud: DescribeInstances failed ({Status}): {Error}", status, FirstError(body));
				return [];
			}
			return ParseInstances(XDocument.Parse(body), null);
		}

		/// <inheritdoc/>
		public async Task RefreshAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			List<UbaCloudHelper> open = helpers.Where(h => h.State != UbaCloudHelperState.Terminated).ToList();
			if (open.Count == 0)
			{
				return;
			}
			List<KeyValuePair<string, string>> p = [];
			for (int i = 0; i < open.Count; ++i)
			{
				p.Add(new($"InstanceId.{i + 1}", open[i].Id));
			}
			Dictionary<string, UbaCloudHelper> now = (await DescribeAsync(p, cancellationToken)).ToDictionary(h => h.Id);
			foreach (UbaCloudHelper helper in open)
			{
				if (now.TryGetValue(helper.Id, out UbaCloudHelper? fresh))
				{
					helper.Address = fresh.Address;
					helper.State = fresh.State;
					if (fresh.Cores > 0)
					{
						helper.Cores = fresh.Cores;
					}
				}
				if (helper.State == UbaCloudHelperState.Terminated)
				{
					helper.EndedUtc ??= DateTime.UtcNow;
				}
			}
		}

		/// <inheritdoc/>
		public async Task TerminateAsync(IReadOnlyList<UbaCloudHelper> helpers, CancellationToken cancellationToken)
		{
			for (int start = 0; start < helpers.Count; start += 100)
			{
				List<KeyValuePair<string, string>> p = [new("Action", "TerminateInstances")];
				List<UbaCloudHelper> batch = helpers.Skip(start).Take(100).ToList();
				for (int i = 0; i < batch.Count; ++i)
				{
					p.Add(new($"InstanceId.{i + 1}", batch[i].Id));
				}
				(int status, string body) = await Ec2Async(p, cancellationToken);
				if (status != 200)
				{
					_logger.LogError("UbaCloud: TerminateInstances failed ({Status}): {Error}; these helpers keep billing until the sweep or their dead-man timer", status, FirstError(body));
					continue;
				}
				foreach (UbaCloudHelper helper in batch)
				{
					helper.State = UbaCloudHelperState.Terminated;
					helper.EndedUtc ??= DateTime.UtcNow;
				}
			}
		}

		/// <inheritdoc/>
		public ValueTask DisposeAsync()
		{
			_http.Dispose();
			return ValueTask.CompletedTask;
		}
	}
}
