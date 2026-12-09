// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// The setup, status, teardown and doctor steps of `-Mode=UbaCloud` for AWS. Every resource it creates carries
	/// the tag uba-cloud:install=&lt;id&gt;, so teardown and doctor find exactly what setup made, in one region.
	/// </summary>
	sealed class UbaCloudAwsAdmin : IDisposable
	{
		const string Ec2Version = "2016-11-15";
		readonly UbaCloudConfig _config;
		readonly UbaCloudAwsCredentials _credentials;
		readonly ILogger _logger;
		readonly HttpClient _http = new() { Timeout = TimeSpan.FromSeconds(60) };

		public UbaCloudAwsAdmin(UbaCloudConfig config, UbaCloudAwsCredentials credentials, ILogger logger)
		{
			_config = config;
			_credentials = credentials;
			_logger = logger;
		}

		string Endpoint(string service) => !String.IsNullOrEmpty(_config.Endpoint) ? _config.Endpoint : $"https://{service}.{_config.Region}.amazonaws.com/";

		/// <summary>The names setup gives its resources.</summary>
		public string SecurityGroupName => $"uba-cloud-{_config.InstallId}";

		/// <summary>The launch template setup creates.</summary>
		public string LaunchTemplateName => $"uba-cloud-{_config.InstallId}";

		async Task<XDocument> Ec2Async(List<KeyValuePair<string, string>> p, CancellationToken cancellationToken, bool allowError = false)
		{
			p.Add(new("Version", Ec2Version));
			(int status, string body) = await AwsSigV4.PostAsync(_http, Endpoint("ec2"), _config.Region, "ec2", p, _credentials, cancellationToken);
			XDocument doc;
			try
			{
				doc = XDocument.Parse(body);
			}
			catch (System.Xml.XmlException)
			{
				doc = new XDocument(new XElement("Raw", body));
			}
			if (status != 200 && !allowError)
			{
				string code = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Code")?.Value ?? status.ToString(CultureInfo.InvariantCulture);
				string message = doc.Descendants().FirstOrDefault(e => e.Name.LocalName == "Message")?.Value ?? String.Empty;
				throw new InvalidOperationException($"{p.First(x => x.Key == "Action").Value} failed: {code}: {message}");
			}
			return doc;
		}

		static IEnumerable<string> Values(XDocument doc, string name) => doc.Descendants().Where(e => e.Name.LocalName == name).Select(e => e.Value);

		List<KeyValuePair<string, string>> TagFilter(string action) => [new("Action", action), new("Filter.1.Name", "tag:uba-cloud:install"), new("Filter.1.Value.1", _config.InstallId)];

		static void AddTags(List<KeyValuePair<string, string>> p, string resourceType, IDictionary<string, string> tags)
		{
			p.Add(new("TagSpecification.1.ResourceType", resourceType));
			int n = 1;
			foreach (KeyValuePair<string, string> tag in tags)
			{
				p.Add(new($"TagSpecification.1.Tag.{n}.Key", tag.Key));
				p.Add(new($"TagSpecification.1.Tag.{n}.Value", tag.Value));
				++n;
			}
		}

		/// <summary>Instance ids of this install's helpers that are not terminated.</summary>
		public async Task<List<(string Id, string State, string? Expires)>> ListHelpersAsync(CancellationToken cancellationToken)
		{
			List<KeyValuePair<string, string>> p = TagFilter("DescribeInstances");
			p.Add(new("Filter.2.Name", "instance-state-name"));
			p.Add(new("Filter.2.Value.1", "pending"));
			p.Add(new("Filter.2.Value.2", "running"));
			p.Add(new("Filter.2.Value.3", "stopping"));
			p.Add(new("Filter.2.Value.4", "stopped"));
			XDocument doc = await Ec2Async(p, cancellationToken);
			List<(string, string, string?)> result = [];
			foreach (XElement item in doc.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "instanceId")))
			{
				string id = item.Elements().First(e => e.Name.LocalName == "instanceId").Value;
				string state = item.Descendants().FirstOrDefault(e => e.Name.LocalName == "name")?.Value ?? "?";
				string? expires = item.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "key" && c.Value == "uba-cloud:expires"))
					.Select(e => e.Elements().FirstOrDefault(c => c.Name.LocalName == "value")?.Value).FirstOrDefault();
				result.Add((id, state, expires));
			}
			return result;
		}

		/// <summary>Setup: security group (helper port from `egressIp` only), launch template from `imageId`. Idempotent.</summary>
		public async Task<string> SetupAsync(string imageId, string egressIp, CancellationToken cancellationToken)
		{
			Dictionary<string, string> tags = new() { ["uba-cloud:install"] = _config.InstallId, ["Name"] = SecurityGroupName };

			string? groupId = Values(await Ec2Async(TagFilter("DescribeSecurityGroups"), cancellationToken), "groupId").FirstOrDefault();
			if (groupId == null)
			{
				List<KeyValuePair<string, string>> p = [new("Action", "CreateSecurityGroup"), new("GroupName", SecurityGroupName),
					new("GroupDescription", "UBA Cloud helpers: UBA agent port from the workstation only")];
				AddTags(p, "security-group", tags);
				groupId = Values(await Ec2Async(p, cancellationToken), "groupId").First();
				_logger.LogInformation("UbaCloud setup: security group {Group}", groupId);
			}
			await AuthorizeAsync(groupId, egressIp, cancellationToken);

			string? templateId = Values(await Ec2Async(TagFilter("DescribeLaunchTemplates"), cancellationToken), "launchTemplateId").FirstOrDefault();
			if (templateId == null)
			{
				List<KeyValuePair<string, string>> p = [new("Action", "CreateLaunchTemplate"), new("LaunchTemplateName", LaunchTemplateName),
					new("LaunchTemplateData.ImageId", imageId),
					new("LaunchTemplateData.SecurityGroupId.1", groupId),
					new("LaunchTemplateData.MetadataOptions.HttpTokens", "required"),   // IMDSv2 only
					new("LaunchTemplateData.InstanceInitiatedShutdownBehavior", "terminate"),
					new("LaunchTemplateData.BlockDeviceMapping.1.DeviceName", "/dev/sda1"),
					new("LaunchTemplateData.BlockDeviceMapping.1.Ebs.VolumeSize", "150"),
					new("LaunchTemplateData.BlockDeviceMapping.1.Ebs.VolumeType", "gp3"),
					new("LaunchTemplateData.BlockDeviceMapping.1.Ebs.DeleteOnTermination", "true")];
				AddTags(p, "launch-template", new Dictionary<string, string>(tags) { ["Name"] = LaunchTemplateName });
				templateId = Values(await Ec2Async(p, cancellationToken), "launchTemplateId").First();
				_logger.LogInformation("UbaCloud setup: launch template {Template} (image {Image}, IMDSv2, no instance profile)", templateId, imageId);
			}
			else if (!String.IsNullOrEmpty(imageId))
			{
				// R5 (UbaCloudAwsAdmin.cs:118): an existing template keeps its old image after a UBA update or -Bake, and helpers
				// then boot an agent that never connects: a new template version with the new image becomes the default
				string? current = await TemplateImageAsync(templateId, cancellationToken);
				if (!String.Equals(current, imageId, StringComparison.Ordinal))
				{
					XDocument made = await Ec2Async([new("Action", "CreateLaunchTemplateVersion"), new("LaunchTemplateId", templateId), new("SourceVersion", "$Default"),
						new("VersionDescription", $"image {imageId}"), new("LaunchTemplateData.ImageId", imageId)], cancellationToken);
					string version = Values(made, "versionNumber").First();
					await Ec2Async([new("Action", "ModifyLaunchTemplate"), new("LaunchTemplateId", templateId), new("SetDefaultVersion", version)], cancellationToken);
					_logger.LogInformation("UbaCloud setup: launch template {Template} version {Version} uses image {Image} (was {Old})", templateId, version, imageId, current ?? "?");
				}
			}
			return LaunchTemplateName;
		}

		/// <summary>The image of a launch template's default version, or null.</summary>
		async Task<string?> TemplateImageAsync(string templateId, CancellationToken cancellationToken)
		{
			XDocument doc = await Ec2Async([new("Action", "DescribeLaunchTemplateVersions"), new("LaunchTemplateId", templateId), new("LaunchTemplateVersion.1", "$Default")], cancellationToken);
			return Values(doc, "imageId").FirstOrDefault();
		}

		/// <summary>
		/// Allow the helper port from this workstation's egress IP only. Each setup adds the current /32 and revokes every
		/// other address on the helper port, so an old workstation address loses access (threat model T12; GCP and Azure
		/// replace their rule the same way).
		/// </summary>
		public async Task AuthorizeAsync(string groupId, string egressIp, CancellationToken cancellationToken)
		{
			List<KeyValuePair<string, string>> p = [new("Action", "AuthorizeSecurityGroupIngress"), new("GroupId", groupId),
				new("IpPermissions.1.IpProtocol", "tcp"),
				new("IpPermissions.1.FromPort", _config.HelperPort.ToString(CultureInfo.InvariantCulture)),
				new("IpPermissions.1.ToPort", _config.HelperPort.ToString(CultureInfo.InvariantCulture)),
				new("IpPermissions.1.IpRanges.1.CidrIp", $"{egressIp}/32"),
				new("IpPermissions.1.IpRanges.1.Description", "UBA Cloud workstation")];
			XDocument doc = await Ec2Async(p, cancellationToken, allowError: true);
			string? code = Values(doc, "Code").FirstOrDefault();
			if (code != null && code != "InvalidPermission.Duplicate")
			{
				throw new InvalidOperationException($"AuthorizeSecurityGroupIngress failed: {code}");
			}
			string current = $"{egressIp}/32";
			string port = _config.HelperPort.ToString(CultureInfo.InvariantCulture);
			foreach ((string fromPort, string toPort, string cidr) in await IngressRulesAsync(groupId, cancellationToken))
			{
				if (fromPort != port || toPort != port || cidr == current)
				{
					continue;
				}
				await Ec2Async([new("Action", "RevokeSecurityGroupIngress"), new("GroupId", groupId),
					new("IpPermissions.1.IpProtocol", "tcp"), new("IpPermissions.1.FromPort", fromPort), new("IpPermissions.1.ToPort", toPort),
					new("IpPermissions.1.IpRanges.1.CidrIp", cidr)], cancellationToken);
				_logger.LogInformation("UbaCloud setup: revoked the old workstation address {Cidr} from security group {Group}", cidr, groupId);
			}
		}

		/// <summary>The group's inbound IPv4 rules as (from port, to port, CIDR); IPv6 ranges are reported with their CIDR too.</summary>
		public async Task<List<(string FromPort, string ToPort, string Cidr)>> IngressRulesAsync(string groupId, CancellationToken cancellationToken)
		{
			XDocument doc = await Ec2Async([new("Action", "DescribeSecurityGroups"), new("GroupId.1", groupId)], cancellationToken);
			List<(string, string, string)> rules = [];
			// "ipPermissions" only: the egress rules are in "ipPermissionsEgress"
			foreach (XElement permission in doc.Descendants().Where(e => e.Name.LocalName == "ipPermissions").SelectMany(e => e.Elements().Where(i => i.Name.LocalName == "item")))
			{
				string from = permission.Elements().FirstOrDefault(e => e.Name.LocalName == "fromPort")?.Value ?? "*";
				string to = permission.Elements().FirstOrDefault(e => e.Name.LocalName == "toPort")?.Value ?? "*";
				foreach (XElement cidr in permission.Descendants().Where(e => e.Name.LocalName is "cidrIp" or "cidrIpv6"))
				{
					rules.Add((from, to, cidr.Value));
				}
				foreach (XElement group in permission.Descendants().Where(e => e.Name.LocalName == "groupId"))
				{
					rules.Add((from, to, "group " + group.Value));
				}
			}
			return rules;
		}

		/// <summary>An available image of this install tagged with `ubaVersion`, or null.</summary>
		public async Task<string?> FindImageAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			if (String.IsNullOrEmpty(ubaVersion))
			{
				return null;
			}
			List<KeyValuePair<string, string>> p = TagFilter("DescribeImages");
			p.Add(new("Owner.1", "self"));
			p.Add(new("Filter.2.Name", "tag:uba-version"));
			p.Add(new("Filter.2.Value.1", ubaVersion));
			p.Add(new("Filter.3.Name", "state"));
			p.Add(new("Filter.3.Value.1", "available"));
			return Values(await Ec2Async(p, cancellationToken), "imageId").FirstOrDefault();
		}

		/// <summary>Teardown, in dependency order: helpers, launch template, security group, this install's images. Returns what was removed.</summary>
		public async Task<List<string>> TeardownAsync(bool deleteImages, CancellationToken cancellationToken)
		{
			List<string> removed = [];
			List<(string Id, string State, string? Expires)> helpers = await ListHelpersAsync(cancellationToken);
			if (helpers.Count > 0)
			{
				List<KeyValuePair<string, string>> p = [new("Action", "TerminateInstances")];
				for (int i = 0; i < helpers.Count; ++i)
				{
					p.Add(new($"InstanceId.{i + 1}", helpers[i].Id));
				}
				await Ec2Async(p, cancellationToken);
				removed.AddRange(helpers.Select(h => $"instance {h.Id}"));
			}
			foreach (string template in Values(await Ec2Async(TagFilter("DescribeLaunchTemplates"), cancellationToken), "launchTemplateId").ToList())
			{
				await Ec2Async([new("Action", "DeleteLaunchTemplate"), new("LaunchTemplateId", template)], cancellationToken);
				removed.Add($"launch template {template}");
			}
			foreach (string group in Values(await Ec2Async(TagFilter("DescribeSecurityGroups"), cancellationToken), "groupId").Distinct().ToList())
			{
				// a group still attached to a terminating instance fails with DependencyViolation: retry for a minute
				for (int attempt = 0; ; ++attempt)
				{
					XDocument doc = await Ec2Async([new("Action", "DeleteSecurityGroup"), new("GroupId", group)], cancellationToken, allowError: true);
					string? code = Values(doc, "Code").FirstOrDefault();
					if (code == null)
					{
						removed.Add($"security group {group}");
						break;
					}
					if (code != "DependencyViolation" || attempt >= 12)
					{
						_logger.LogWarning("UbaCloud teardown: security group {Group} not deleted ({Code}); run -Teardown again", group, code);
						break;
					}
					await Task.Delay(TimeSpan.FromSeconds(5), cancellationToken);
				}
			}
			if (deleteImages)
			{
				List<KeyValuePair<string, string>> p = TagFilter("DescribeImages");
				p.Add(new("Owner.1", "self"));
				XDocument images = await Ec2Async(p, cancellationToken);
				// R5 (UbaCloudAwsBake.cs:218): an image's snapshot (150 GB) bills monthly after DeregisterImage: delete it too
				List<string> snapshots = Values(images, "snapshotId").Distinct().ToList();
				foreach (string image in Values(images, "imageId").Distinct().ToList())
				{
					await Ec2Async([new("Action", "DeregisterImage"), new("ImageId", image)], cancellationToken);
					removed.Add($"image {image}");
				}
				List<KeyValuePair<string, string>> s = TagFilter("DescribeSnapshots");
				s.Add(new("Owner.1", "self"));
				snapshots.AddRange(Values(await Ec2Async(s, cancellationToken), "snapshotId"));
				foreach (string snapshot in snapshots.Distinct().ToList())
				{
					XDocument doc = await Ec2Async([new("Action", "DeleteSnapshot"), new("SnapshotId", snapshot)], cancellationToken, allowError: true);
					string? code = Values(doc, "Code").FirstOrDefault();
					if (code == null || code == "InvalidSnapshot.NotFound")
					{
						removed.Add($"snapshot {snapshot}");
					}
					else
					{
						_logger.LogWarning("UbaCloud teardown: snapshot {Snapshot} not deleted ({Code}); run -Teardown again", snapshot, code);
					}
				}
			}
			return removed;
		}

		/// <summary>Doctor: helpers past their expires tag, the launch template's image vs this engine's UBA version.</summary>
		public async Task<List<string>> DoctorAsync(string ubaVersion, CancellationToken cancellationToken)
		{
			List<string> findings = [];
			foreach ((string id, string state, string? expires) in await ListHelpersAsync(cancellationToken))
			{
				if (expires != null && DateTime.TryParse(expires, CultureInfo.InvariantCulture, DateTimeStyles.AdjustToUniversal | DateTimeStyles.AssumeUniversal, out DateTime e) && e < DateTime.UtcNow)
				{
					findings.Add($"orphan: helper {id} ({state}) expired at {expires}: `-Mode=UbaCloud -Teardown` or the next build's sweep removes it");
				}
			}
			// T12: the security group admits exactly one address, on the helper port
			foreach (string group in Values(await Ec2Async(TagFilter("DescribeSecurityGroups"), cancellationToken), "groupId").Distinct().ToList())
			{
				List<(string FromPort, string ToPort, string Cidr)> rules = await IngressRulesAsync(group, cancellationToken);
				string port = _config.HelperPort.ToString(CultureInfo.InvariantCulture);
				if (rules.Count != 1 || rules[0].FromPort != port || rules[0].ToPort != port || !rules[0].Cidr.EndsWith("/32", StringComparison.Ordinal))
				{
					findings.Add($"security group {group} admits {(rules.Count == 0 ? "nothing" : String.Join(", ", rules.Select(r => $"{r.Cidr} on {r.FromPort}-{r.ToPort}")))}; expected only this workstation's /32 on port {port}: run `-Mode=UbaCloud -Setup` (it replaces the address)");
				}
			}
			// R5 (UbaCloudAwsAdmin.cs:243): the image the launch template actually uses, not any image of the install
			string? templateId = Values(await Ec2Async(TagFilter("DescribeLaunchTemplates"), cancellationToken), "launchTemplateId").FirstOrDefault();
			string? templateImage = templateId == null ? null : await TemplateImageAsync(templateId, cancellationToken);
			if (templateId == null)
			{
				findings.Add("no launch template of this install: run `-Mode=UbaCloud -Setup`");
				return findings;
			}
			if (String.IsNullOrEmpty(templateImage))
			{
				findings.Add($"launch template {templateId} names no image: run `-Mode=UbaCloud -Setup`");
				return findings;
			}
			XDocument doc = await Ec2Async([new("Action", "DescribeImages"), new("ImageId.1", templateImage)], cancellationToken);
			List<string> versions = doc.Descendants().Where(e => e.Name.LocalName == "item" && e.Elements().Any(c => c.Name.LocalName == "key" && c.Value == "uba-version"))
				.Select(e => e.Elements().FirstOrDefault(c => c.Name.LocalName == "value")?.Value ?? String.Empty).ToList();
			if (!Values(doc, "imageId").Any())
			{
				findings.Add($"launch template {templateId} uses image {templateImage}, which no longer exists: run `-Mode=UbaCloud -Setup` (it bakes one)");
			}
			else if (versions.Count == 0)
			{
				findings.Add($"launch template image {templateImage} has no uba-version tag: helpers and host must match; run `-Mode=UbaCloud -Setup -Bake`");
			}
			else if (!String.IsNullOrEmpty(ubaVersion) && !versions.Contains(ubaVersion))
			{
				findings.Add($"launch template image {templateImage} has UBA version {String.Join(", ", versions)}, this engine has {ubaVersion}: helpers and host must match; run `-Mode=UbaCloud -Setup` (it bakes and switches the template)");
			}
			return findings;
		}

		/// <inheritdoc/>
		public void Dispose() => _http.Dispose();
	}
}
