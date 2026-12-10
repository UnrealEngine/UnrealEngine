// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde;
using EpicGames.Horde.Ugs;
using UnrealGameSync.Metadata;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// HordeBadgeVerifier re-reads badge states from the Horde jobs their URLs point at. A fake handler stands in
	/// for the Horde server so the tests can check which jobs are requested, how the per-step state is derived and
	/// how failures are absorbed.
	/// </summary>
	public sealed class HordeBadgeVerifierTests
	{
		const string JobId = "6abf0703f51803bfa0a1f82c";
		const string OtherJobId = "6abf0b7c3d0e231674bdbcee";
		const string ExpectedQuery = "?filter=labels,batches";

		sealed class FakeHordeHandler : HttpMessageHandler
		{
			public List<string> Requests { get; } = new List<string>();
			public Dictionary<string, string> JobsById { get; } = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);

			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				Requests.Add(request.RequestUri!.PathAndQuery);

				string path = request.RequestUri.AbsolutePath;
				string jobId = path.Substring(path.LastIndexOf('/') + 1);
				if (JobsById.TryGetValue(jobId, out string? json))
				{
					return Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(json, Encoding.UTF8, "application/json") });
				}
				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.NotFound) { Content = new StringContent("not found") });
			}
		}

		/// <summary>
		/// A job response as the server shapes it with ?filter=labels,batches: the labels, and one batch holding the steps.
		/// </summary>
		static string JobJson(string jobId, string[] labels, string[]? steps)
		{
			string batches = (steps == null) ? String.Empty : $",\"batches\":[{{\"id\":\"0001\",\"steps\":[{String.Join(',', steps)}]}}]";
			return $"{{\"id\":\"{jobId}\",\"name\":\"Incremental CI\",\"labels\":[{String.Join(',', labels)}]{batches}}}";
		}

		static string LabelJson(string? ugsName, string state, string outcome, params string[] stepIds)
		{
			string name = (ugsName == null) ? String.Empty : $"\"ugsName\":\"{ugsName}\",";
			return $"{{{name}\"state\":\"{state}\",\"outcome\":\"{outcome}\",\"steps\":[{String.Join(',', stepIds.Select(x => $"\"{x}\""))}]}}";
		}

		static string StepJson(string id, string state, string outcome)
		{
			return $"{{\"id\":\"{id}\",\"state\":\"{state}\",\"outcome\":\"{outcome}\"}}";
		}

		static UgsBadge Badge(string name, string? jobId, int labelIdx, UgsBadgeState state = UgsBadgeState.Starting)
		{
			Uri? url = (jobId == null) ? null : new Uri($"https://horde.example.com/job/{jobId}?label={labelIdx}");
			return new UgsBadge(name, state, url);
		}

		static (HordeBadgeVerifier Verifier, FakeHordeHandler Handler) Create()
		{
			FakeHordeHandler handler = new FakeHordeHandler();
			HttpClient httpClient = new HttpClient(handler) { BaseAddress = new Uri("https://horde.example.com/") };
			return (new HordeBadgeVerifier(new HordeHttpClient(httpClient)), handler);
		}

		[Fact]
		public async Task BadgesOnTheSameJobShareOneFilteredRequest()
		{
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId,
				new[]
				{
					LabelJson("Editor", "Complete", "Warnings", "0010"),
					LabelJson("EdTest", "Complete", "Success", "0011"),
					LabelJson("Test", "Complete", "Failure", "0012"),
					LabelJson("Cook", "Running", "Success", "0013", "0011"),
				},
				new[]
				{
					StepJson("0010", "Completed", "Warnings"),
					StepJson("0011", "Completed", "Success"),
					StepJson("0012", "Completed", "Failure"),
					StepJson("0013", "Running", "Unspecified"),
				});

			UgsBadge[] badges =
			{
				Badge("EdTest", JobId, 1),
				Badge("Test", JobId, 2),
				Badge("Cook", JobId, 3),
				Badge("Editor", JobId, 0, UgsBadgeState.Success),
			};

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			string request = Assert.Single(handler.Requests);
			Assert.Equal($"/api/v1/jobs/{JobId}{ExpectedQuery}", request);
			Assert.Equal(1, verifier.JobsFetched);
			Assert.Equal(0, verifier.JobsFailed);

			Assert.Equal(new[] { UgsBadgeState.Success, UgsBadgeState.Failure, UgsBadgeState.Starting, UgsBadgeState.Warning }, verified.Select(x => x.State).ToArray());
			Assert.All(verified, x => Assert.True(x.Verified));
			Assert.Equal(new[] { "EdTest", "Test", "Cook", "Editor" }, verified.Select(x => x.FullName).ToArray());
		}

		[Fact]
		public async Task SkippedStepsFollowTheBadgeFeedNotTheJobApi()
		{
			// The job API reports every one of these labels as Complete/Failure, because a skipped step counts as a
			// failure there. The badges Horde publishes are computed from the steps, and that is what must come back.
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId,
				new[]
				{
					LabelJson("Skipped", "Complete", "Failure", "0001", "0002"),
					LabelJson("SkippedWithWarnings", "Complete", "Failure", "0001", "0003"),
					LabelJson("SkippedAfterFailure", "Complete", "Failure", "0004"),
					LabelJson("NotBuilt", "Unspecified", "Success"),
					LabelJson("Aborted", "Complete", "Failure", "0005", "0002"),
				},
				new[]
				{
					StepJson("0001", "Skipped", "Unspecified"),
					StepJson("0002", "Completed", "Success"),
					StepJson("0003", "Completed", "Warnings"),
					StepJson("0004", "Skipped", "Failure"),
					StepJson("0005", "Aborted", "Unspecified"),
				});

			UgsBadge[] badges =
			{
				Badge("Skipped", JobId, 0),
				Badge("SkippedWithWarnings", JobId, 1),
				Badge("SkippedAfterFailure", JobId, 2),
				Badge("NotBuilt", JobId, 3),
				Badge("Aborted", JobId, 4),
			};

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			Assert.All(verified, x => Assert.True(x.Verified));
			Assert.Equal(new[] { UgsBadgeState.Skipped, UgsBadgeState.Warning, UgsBadgeState.Failure, UgsBadgeState.Skipped, UgsBadgeState.Skipped }, verified.Select(x => x.State).ToArray());
		}

		[Fact]
		public async Task JobsWithoutBatchesFallBackToTheLabelOutcome()
		{
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId, new[] { LabelJson("EdTest", "Complete", "Warnings", "0001"), LabelJson("Cook", "Running", "Success", "0002") }, steps: null);

			UgsBadge[] badges = { Badge("EdTest", JobId, 0), Badge("Cook", JobId, 1) };

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			Assert.Equal(UgsBadgeState.Warning, verified[0].State);
			Assert.Equal(UgsBadgeState.Starting, verified[1].State);
			Assert.All(verified, x => Assert.True(x.Verified));
		}

		[Fact]
		public async Task UnreadableJobsLeaveBadgesUnchanged()
		{
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId, new[] { LabelJson("EdTest", "Complete", "Success", "0001") }, new[] { StepJson("0001", "Completed", "Success") });

			UgsBadge[] badges = { Badge("EdTest", JobId, 0), Badge("Cook", OtherJobId, 0) };

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			Assert.Equal(2, handler.Requests.Count);
			Assert.Equal(1, verifier.JobsFetched);
			Assert.Equal(1, verifier.JobsFailed);
			Assert.NotNull(verifier.FirstError);

			Assert.Equal(UgsBadgeState.Success, verified[0].State);
			Assert.True(verified[0].Verified);
			Assert.Equal(UgsBadgeState.Starting, verified[1].State);
			Assert.False(verified[1].Verified);
		}

		[Fact]
		public async Task BadgesWithoutAUsableLabelAreLeftAlone()
		{
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId,
				new[]
				{
					LabelJson("EdTest", "Complete", "Success", "0001"),
					LabelJson(null, "Complete", "Success", "0001"),    // a label with no UGS name never produces a badge
				},
				new[] { StepJson("0001", "Completed", "Success") });
			handler.JobsById[OtherJobId] = $"{{\"id\":\"{OtherJobId}\",\"name\":\"No labels\"}}";

			UgsBadge[] badges =
			{
				Badge("EdTest", JobId, 5),                                              // label index past the end
				Badge("Cook", JobId, 0),                                                // label belongs to a different badge
				Badge("Anonymous", JobId, 1),                                           // label has no UGS name
				Badge("Test", OtherJobId, 0),                                           // job has no labels
				new UgsBadge("Merge", UgsBadgeState.Starting, new Uri("https://robomerge.example.com/#FORTNITE")), // not a job link
				new UgsBadge("Local", UgsBadgeState.Starting, null),
			};

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			// Both jobs were read fine; it is the guards, not a fetch failure, that left the badges alone
			Assert.Equal(2, handler.Requests.Count);
			Assert.Equal(2, verifier.JobsFetched);
			Assert.Equal(0, verifier.JobsFailed);

			Assert.All(verified, x => Assert.False(x.Verified));
			Assert.All(verified, x => Assert.Equal(UgsBadgeState.Starting, x.State));
		}

		[Fact]
		public async Task LabelledBadgesMatchTheirLabelByFullName()
		{
			(HordeBadgeVerifier verifier, FakeHordeHandler handler) = Create();
			handler.JobsById[JobId] = JobJson(JobId,
				new[] { LabelJson("Editor:Win64", "Complete", "Success", "0001"), LabelJson("Editor", "Complete", "Failure", "0002") },
				new[] { StepJson("0001", "Completed", "Success"), StepJson("0002", "Completed", "Failure") });

			UgsBadge[] badges = { Badge("Editor:Win64", JobId, 0), Badge("Editor:Mac", JobId, 1) };

			IReadOnlyList<UgsBadge> verified = await verifier.VerifyAsync(badges, CancellationToken.None);

			// Full name matches the label exactly
			Assert.Equal(UgsBadgeState.Success, verified[0].State);
			Assert.True(verified[0].Verified);
			// The label is named after the badge's base name, which is also accepted
			Assert.Equal(UgsBadgeState.Failure, verified[1].State);
			Assert.True(verified[1].Verified);
		}
	}
}
