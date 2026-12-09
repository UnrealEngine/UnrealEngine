// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Formats.Tar;
using System.Globalization;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// The automatic helper image bake of `-Mode=UbaCloud -Setup`, so setup needs no -ImageId:
	///  1. pack this engine's UBA agent binaries (UbaAgent.exe, UbaDetours.dll, UbaWine.dll.so, UbaAgent.toml) and the bake
	///     scripts (Engine/Extras/UBACloud/Images/bake.sh, start-agent.sh) into one archive, SHA-256 checked;
	///  2. put it into a private S3 bucket created for the bake, and give the builder a presigned GET URL (1 hour): the
	///     builder holds no credentials;
	///  3. start one on-demand builder from Canonical's newest Ubuntu 24.04 image with user data that downloads, checks and
	///     runs bake.sh, then powers off;
	///  4. CreateImage from the stopped builder, tagged uba-cloud:install and uba-version (helpers and host must match);
	///  5. terminate the builder and delete the object and the bucket, whatever happened.
	/// </summary>
	sealed class UbaCloudAwsBake : IDisposable
	{
		const string Ec2Version = "2016-11-15";
		const string CanonicalOwner = "099720109477";
		static readonly string[] s_agentFiles = ["UbaAgent.exe", "UbaDetours.dll", "UbaWine.dll.so", "UbaAgent.toml"];

		readonly UbaCloudConfig _config;
		readonly UbaCloudAwsCredentials _credentials;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromMinutes(5) };

		/// <summary>Seconds between polls (tests set it low).</summary>
		public int PollSeconds { get; set; } = 15;

		/// <summary>Builder instance type.</summary>
		public string BuilderType { get; set; } = "c6i.large";

		public UbaCloudAwsBake(UbaCloudConfig config, UbaCloudAwsCredentials credentials, ILogger logger)
		{
			_config = config;
			_credentials = credentials;
			_logger = logger;
		}

		bool Fake => !String.IsNullOrEmpty(_config.Endpoint);

		async Task<XDocument> Ec2Async(List<KeyValuePair<string, string>> p, CancellationToken cancellationToken)
		{
			p.Add(new("Version", Ec2Version));
			string endpoint = Fake ? _config.Endpoint : $"https://ec2.{_config.Region}.amazonaws.com/";
			(int status, string body) = await AwsSigV4.PostAsync(_http, endpoint, _config.Region, "ec2", p, _credentials, cancellationToken);
			XDocument doc = XDocument.Parse(body);
			if (status != 200)
			{
				string code = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Code")?.Value ?? status.ToString(CultureInfo.InvariantCulture);
				string message = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Message")?.Value ?? String.Empty;
				throw new InvalidOperationException($"{p.First(x => x.Key == "Action").Value} failed: {code}: {message}");
			}
			return doc;
		}

		(string Scheme, string Host, string Path) S3Location(string bucket, string key)
		{
			if (Fake)
			{
				Uri baseUri = new(_config.Endpoint);
				return (baseUri.Scheme, baseUri.Authority, "/" + bucket + (key.Length > 0 ? "/" + key : ""));
			}
			return ("https", $"{bucket}.s3.{_config.Region}.amazonaws.com", "/" + key);
		}

		async Task S3Async(HttpMethod method, string bucket, string key, byte[] body, CancellationToken cancellationToken)
		{
			(string scheme, string host, string path) = S3Location(bucket, key);
			Dictionary<string, string> headers = AwsSigV4.SignRequest(method.Method, host, path, "", _config.Region, "s3", body, _credentials, DateTime.UtcNow);
			using HttpRequestMessage request = new(method, new Uri($"{scheme}://{host}{AwsSigV4.CanonicalPath(path)}"));
			if (body.Length > 0 || method == HttpMethod.Put)
			{
				request.Content = new ByteArrayContent(body);
			}
			foreach (KeyValuePair<string, string> h in headers)
			{
				request.Headers.TryAddWithoutValidation(h.Key, h.Value);
			}
			using HttpResponseMessage response = await _http.SendAsync(request, cancellationToken);
			if (!response.IsSuccessStatusCode && !(method == HttpMethod.Delete && (int)response.StatusCode == 404))
			{
				string text = UbaCloudRedactor.Redact(await response.Content.ReadAsStringAsync(cancellationToken));
				throw new InvalidOperationException($"S3 {method} {bucket}/{key} failed ({(int)response.StatusCode}): {(text.Length > 300 ? text[..300] : text)}");
			}
		}

		/// <summary>The bake archive: bake.sh, start-agent.sh and uba.tar.gz (the agent binaries). Returns (bytes, sha256 hex of uba.tar.gz).</summary>
		public static (byte[] Archive, string InnerSha256) PackArchive(string agentDir, string imagesDir)
		{
			byte[] inner = TarGz(s_agentFiles.Where(f => File.Exists(Path.Combine(agentDir, f))).Select(f => (f, File.ReadAllBytes(Path.Combine(agentDir, f)))));
			if (!File.Exists(Path.Combine(agentDir, "UbaAgent.exe")) || !File.Exists(Path.Combine(agentDir, "UbaWine.dll.so")))
			{
				throw new FileNotFoundException($"UbaAgent.exe and UbaWine.dll.so are needed in {agentDir}");
			}
			string innerSha = AwsSigV4.Sha256Hex(inner);
			byte[] outer = TarGz([
				("bake.sh", File.ReadAllBytes(Path.Combine(imagesDir, "bake.sh"))),
				("start-agent.sh", File.ReadAllBytes(Path.Combine(imagesDir, "start-agent.sh"))),
				("uba.tar.gz", inner)]);
			return (outer, innerSha);
		}

		static byte[] TarGz(IEnumerable<(string Name, byte[] Data)> files)
		{
			using MemoryStream output = new();
			using (GZipStream gzip = new(output, CompressionLevel.Optimal, leaveOpen: true))
			using (TarWriter tar = new(gzip, TarEntryFormat.Pax, leaveOpen: true))
			{
				foreach ((string name, byte[] data) in files)
				{
					PaxTarEntry entry = new(TarEntryType.RegularFile, name)
					{
						Mode = name.EndsWith(".sh", StringComparison.Ordinal) || name.EndsWith(".exe", StringComparison.Ordinal)
							? UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute | UnixFileMode.GroupRead | UnixFileMode.GroupExecute | UnixFileMode.OtherRead | UnixFileMode.OtherExecute
							: UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.GroupRead | UnixFileMode.OtherRead,
						DataStream = new MemoryStream(data),
					};
					tar.WriteEntry(entry);
				}
			}
			return output.ToArray();
		}

		/// <summary>GetConsoleOutput's text (base64 in the reply), or empty.</summary>
		static string Values64(XDocument doc)
		{
			string? output = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "output")?.Value;
			try
			{
				return String.IsNullOrEmpty(output) ? String.Empty : Encoding.UTF8.GetString(Convert.FromBase64String(output));
			}
			catch (FormatException)
			{
				return output ?? String.Empty;
			}
		}

		/// <summary>The builder's user data (download, check, bake, power off). Exposed for tests.</summary>
		public static string BuilderUserData(string url, string outerSha, string innerSha) => String.Join("\n",
			"#!/bin/bash",
			"set -euo pipefail",
			// R5 (UbaCloudAwsBake.cs:141): a failed step powers the builder off at once with a marker on the console, which
			// the poller reads (before, the builder kept running and setup polled for 45 minutes)
			"trap 'rc=$?; if [ $rc -ne 0 ]; then echo \"UBA-BAKE-FAILED rc=$rc\" | tee /dev/console /dev/ttyS0 >/dev/null 2>&1 || true; shutdown -h now; fi' EXIT",
			"exec > /var/log/uba-bake.log 2>&1",
			"mkdir -p /tmp/uba-bake && cd /tmp/uba-bake",
			$"curl -fsSL '{url}' -o bake.tgz",
			$"echo '{outerSha}  bake.tgz' | sha256sum -c -",
			"tar -xzf bake.tgz",
			$"bash ./bake.sh file:///tmp/uba-bake/uba.tar.gz {innerSha}",
			"shutdown -h now",
			"");

		async Task<string> NewestUbuntuAsync(CancellationToken cancellationToken)
		{
			XDocument doc = await Ec2Async([new("Action", "DescribeImages"), new("Owner.1", CanonicalOwner),
				new("Filter.1.Name", "name"), new("Filter.1.Value.1", "ubuntu/images/hvm-ssd-gp3/ubuntu-noble-24.04-amd64-server-*"),
				new("Filter.2.Name", "state"), new("Filter.2.Value.1", "available")], cancellationToken);
			List<(string Id, string Created)> images = doc.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "imageId"))
				.Select(e => (Id: e.Elements().First(c => c.Name.LocalName == "imageId").Value,
					Created: e.Elements().FirstOrDefault(c => c.Name.LocalName == "creationDate")?.Value ?? ""))
				.OrderByDescending(x => x.Created, StringComparer.Ordinal).ToList();
			return images.Count > 0 ? images[0].Id : throw new InvalidOperationException("no Canonical Ubuntu 24.04 image found in the region");
		}

		/// <summary>Bake a helper image for `ubaVersion`; returns its image id. Every temporary resource is removed.</summary>
		public async Task<string> BakeAsync(string agentDir, string imagesDir, string ubaVersion, CancellationToken cancellationToken)
		{
			(byte[] archive, string innerSha) = PackArchive(agentDir, imagesDir);
			string outerSha = AwsSigV4.Sha256Hex(archive);
#pragma warning disable CA1308 // S3 bucket names must be lowercase
			string bucket = $"uba-cloud-bake-{_config.InstallId}-{Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(4))}".ToLowerInvariant();
#pragma warning restore CA1308
			bucket = bucket.Length > 63 ? bucket[..63] : bucket;
			const string Key = "bake.tgz";
			string? builder = null;
			bool bucketMade = false, objectMade = false;
			try
			{
				byte[] location = _config.Region == "us-east-1" ? [] : Encoding.UTF8.GetBytes(
					$"<CreateBucketConfiguration xmlns=\"http://s3.amazonaws.com/doc/2006-03-01/\"><LocationConstraint>{_config.Region}</LocationConstraint></CreateBucketConfiguration>");
				await S3Async(HttpMethod.Put, bucket, "", location, cancellationToken);
				bucketMade = true;
				await S3Async(HttpMethod.Put, bucket, Key, archive, cancellationToken);
				objectMade = true;
				(string scheme, string host, string path) = S3Location(bucket, Key);
				string url = AwsSigV4.Presign(scheme, host, path, _config.Region, "s3", _credentials, 3600, DateTime.UtcNow);
				_logger.LogInformation("UbaCloud bake: {Bytes:N0} bytes of UBA {Version} staged in a private bucket for the builder", archive.Length, ubaVersion);

				string baseImage = await NewestUbuntuAsync(cancellationToken);
				string userData = Convert.ToBase64String(Encoding.UTF8.GetBytes(BuilderUserData(url, outerSha, innerSha)));
				UbaCloudRedactor.Register(userData);
				string expires = DateTime.UtcNow.AddMinutes(90).ToString("o", CultureInfo.InvariantCulture);
				XDocument run = await Ec2Async([new("Action", "RunInstances"), new("ImageId", baseImage), new("InstanceType", BuilderType),
					new("MinCount", "1"), new("MaxCount", "1"), new("UserData", userData), new("InstanceInitiatedShutdownBehavior", "stop"),
					new("MetadataOptions.HttpTokens", "required"),
					new("TagSpecification.1.ResourceType", "instance"),
					new("TagSpecification.1.Tag.1.Key", "uba-cloud:install"), new("TagSpecification.1.Tag.1.Value", _config.InstallId),
					new("TagSpecification.1.Tag.2.Key", "uba-cloud:role"), new("TagSpecification.1.Tag.2.Value", "builder"),
					new("TagSpecification.1.Tag.3.Key", "uba-cloud:expires"), new("TagSpecification.1.Tag.3.Value", expires)], cancellationToken);
				builder = run.Descendants().First(e => e.Name.LocalName == "instanceId").Value;
				_logger.LogInformation("UbaCloud bake: builder {Builder} from {Image} ({Type}); baking takes about 10 minutes", builder, baseImage, BuilderType);

				DateTime deadline = DateTime.UtcNow.AddMinutes(45);
				for (; ; )
				{
					XDocument d = await Ec2Async([new("Action", "DescribeInstances"), new("InstanceId.1", builder)], cancellationToken);
					string state = d.Descendants().FirstOrDefault(e => e.Name.LocalName == "instanceState")?.Elements().FirstOrDefault(e => e.Name.LocalName == "name")?.Value ?? "pending";
					if (state == "stopped")
					{
						// R5: a failed bake also stops the builder: its console says so
						XDocument console = await Ec2Async([new("Action", "GetConsoleOutput"), new("InstanceId", builder), new("Latest", "true")], cancellationToken);
						string text = Values64(console);
						if (text.Contains("UBA-BAKE-FAILED", StringComparison.Ordinal))
						{
							throw new InvalidOperationException($"the bake failed on the builder {builder} ({text[text.IndexOf("UBA-BAKE-FAILED", StringComparison.Ordinal)..].Split('\n')[0].Trim()}; /var/log/uba-bake.log on its disk)");
						}
						break;
					}
					if (state is "terminated" or "shutting-down" || DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"the builder {builder} ended as '{state}' before the bake finished (its console output shows /var/log/uba-bake.log)");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}

				string name = $"uba-cloud-{_config.InstallId}-{new string(ubaVersion.Select(c => Char.IsLetterOrDigit(c) || c is '.' or '-' or '_' ? c : '-').ToArray())}-{DateTime.UtcNow:yyyyMMddHHmmss}";
				// R5 (UbaCloudAwsBake.cs:218): the snapshot is tagged too (teardown deletes it; the IAM policy lets CreateImage
				// make only install-tagged images and snapshots, from install-tagged instances); NoReboot (the builder is stopped)
				XDocument made = await Ec2Async([new("Action", "CreateImage"), new("InstanceId", builder), new("Name", name), new("NoReboot", "true"),
					new("Description", "UBA Cloud helper: Ubuntu 24.04, WineHQ, UbaAgent (Engine/Extras/UBACloud/Images/bake.sh)"),
					new("TagSpecification.1.ResourceType", "image"),
					new("TagSpecification.1.Tag.1.Key", "uba-cloud:install"), new("TagSpecification.1.Tag.1.Value", _config.InstallId),
					new("TagSpecification.1.Tag.2.Key", "uba-version"), new("TagSpecification.1.Tag.2.Value", ubaVersion),
					new("TagSpecification.2.ResourceType", "snapshot"),
					new("TagSpecification.2.Tag.1.Key", "uba-cloud:install"), new("TagSpecification.2.Tag.1.Value", _config.InstallId),
					new("TagSpecification.2.Tag.2.Key", "uba-version"), new("TagSpecification.2.Tag.2.Value", ubaVersion)], cancellationToken);
				string imageId = made.Descendants().First(e => e.Name.LocalName == "imageId").Value;
				deadline = DateTime.UtcNow.AddMinutes(30);
				for (; ; )
				{
					XDocument d = await Ec2Async([new("Action", "DescribeImages"), new("ImageId.1", imageId)], cancellationToken);
					string state = d.Descendants().FirstOrDefault(e => e.Name.LocalName == "imageState")?.Value ?? "pending";
					if (state == "available")
					{
						break;
					}
					if (state is "failed" or "invalid" || DateTime.UtcNow > deadline)
					{
						throw new InvalidOperationException($"image {imageId} ended as '{state}'");
					}
					await Task.Delay(TimeSpan.FromSeconds(PollSeconds), cancellationToken);
				}
				_logger.LogInformation("UbaCloud bake: image {Image} ({Name}) is available, tagged uba-version={Version}", imageId, name, ubaVersion);
				return imageId;
			}
			finally
			{
				using CancellationTokenSource cleanup = new(TimeSpan.FromMinutes(2));
				if (builder != null)
				{
					try
					{
						await Ec2Async([new("Action", "TerminateInstances"), new("InstanceId.1", builder)], cleanup.Token);
					}
					catch (Exception ex)
					{
						_logger.LogWarning("UbaCloud bake: builder {Builder} not terminated ({Message}): -Mode=UbaCloud -Teardown removes it", builder, UbaCloudRedactor.Redact(ex.Message));
					}
				}
				try
				{
					if (objectMade)
					{
						await S3Async(HttpMethod.Delete, bucket, Key, [], cleanup.Token);
					}
					if (bucketMade)
					{
						await S3Async(HttpMethod.Delete, bucket, "", [], cleanup.Token);
					}
				}
				catch (Exception ex)
				{
					_logger.LogWarning("UbaCloud bake: bucket {Bucket} not removed ({Message}); delete it by hand", bucket, UbaCloudRedactor.Redact(ex.Message));
				}
			}
		}

		/// <inheritdoc/>
		public void Dispose() => _http.Dispose();
	}
}
