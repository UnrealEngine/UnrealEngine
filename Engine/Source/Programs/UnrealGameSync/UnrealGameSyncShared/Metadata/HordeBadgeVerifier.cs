// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde;
using EpicGames.Horde.Jobs;

namespace UnrealGameSync.Metadata
{
	/// <summary>
	/// Re-reads the state of badges from the Horde jobs they link to, for callers that want to confirm what the
	/// metadata service reported - after a job was re-run, or if an update from Horde was lost. Each job is fetched
	/// once and shared by every badge that points at it. Failures are counted rather than thrown: a badge whose job
	/// cannot be read keeps the state the feed reported.
	///
	/// Intended for one verification run: cached jobs are never refreshed, and the cancellation token of the first
	/// call to ask for a job is the one its fetch observes.
	/// </summary>
	public sealed class HordeBadgeVerifier : IDisposable
	{
		readonly HordeHttpClient _hordeHttpClient;
		readonly SemaphoreSlim _semaphore;
		readonly ConcurrentDictionary<string, Lazy<Task<GetJobResponse?>>> _jobs = new ConcurrentDictionary<string, Lazy<Task<GetJobResponse?>>>(StringComparer.OrdinalIgnoreCase);

		int _jobsFetched;
		int _jobsFailed;
		string? _firstError;

		/// <summary>
		/// Timeout for each job request
		/// </summary>
		public TimeSpan Timeout { get; init; } = TimeSpan.FromSeconds(20.0);

		/// <summary>
		/// Number of jobs read successfully
		/// </summary>
		public int JobsFetched => _jobsFetched;

		/// <summary>
		/// Number of jobs that could not be read
		/// </summary>
		public int JobsFailed => _jobsFailed;

		/// <summary>
		/// Message from the first failed job request, for reporting
		/// </summary>
		public string? FirstError => _firstError;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="hordeHttpClient">Authenticated Horde client</param>
		/// <param name="maxConcurrency">Maximum number of job requests in flight at once</param>
		public HordeBadgeVerifier(HordeHttpClient hordeHttpClient, int maxConcurrency = 8)
		{
			_hordeHttpClient = hordeHttpClient;
			_semaphore = new SemaphoreSlim(maxConcurrency);
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			_semaphore.Dispose();
		}

		/// <summary>
		/// Replaces each badge's state with the state of the label it links to. Badges whose URL is not a Horde job
		/// link, whose job cannot be read, or whose label index no longer matches the badge are returned unchanged
		/// with <see cref="UgsBadge.Verified"/> left false.
		/// </summary>
		public async Task<IReadOnlyList<UgsBadge>> VerifyAsync(IReadOnlyList<UgsBadge> badges, CancellationToken cancellationToken)
		{
			(string JobId, int LabelIdx)?[] links = new (string, int)?[badges.Count];
			List<Task<GetJobResponse?>> fetchTasks = new List<Task<GetJobResponse?>>();
			for (int idx = 0; idx < badges.Count; idx++)
			{
				if (UgsMetadataUtils.TryParseHordeJobUrl(badges[idx].Url, out string jobId, out int labelIdx))
				{
					links[idx] = (jobId, labelIdx);
					fetchTasks.Add(GetJobAsync(jobId, cancellationToken));
				}
			}
			await Task.WhenAll(fetchTasks);

			Dictionary<string, IReadOnlyDictionary<JobStepId, GetJobStepResponse>> stepsByJob = new Dictionary<string, IReadOnlyDictionary<JobStepId, GetJobStepResponse>>(StringComparer.OrdinalIgnoreCase);

			UgsBadge[] result = new UgsBadge[badges.Count];
			for (int idx = 0; idx < badges.Count; idx++)
			{
				UgsBadge badge = badges[idx];
				result[idx] = badge;

				if (links[idx] == null)
				{
					continue;
				}

				(string jobId, int labelIdx) = links[idx]!.Value;
				GetJobResponse? job = await GetJobAsync(jobId, cancellationToken);
				if (job?.Labels == null || labelIdx >= job.Labels.Count)
				{
					continue;
				}

				// Label indices are positions in the job's graph. If the graph was replaced after the badge was
				// written, the index may now point at a different label, so only trust it when the names agree.
				// Horde only publishes badges for labels that have a UGS name, so a label without one cannot be
				// where this badge came from.
				GetLabelStateResponse label = job.Labels[labelIdx];
				if (label.UgsName == null || (!String.Equals(label.UgsName, badge.FullName, StringComparison.OrdinalIgnoreCase) && !String.Equals(label.UgsName, badge.Name, StringComparison.OrdinalIgnoreCase)))
				{
					continue;
				}

				if (!stepsByJob.TryGetValue(jobId, out IReadOnlyDictionary<JobStepId, GetJobStepResponse>? stepsById))
				{
					stepsById = (job.Batches ?? Enumerable.Empty<GetJobBatchResponse>()).SelectMany(x => x.Steps).ToDictionary(x => x.Id, x => x);
					stepsByJob.Add(jobId, stepsById);
				}

				result[idx] = badge with { State = UgsMetadataUtils.GetBadgeState(label, stepsById), Verified = true };
			}
			return result;
		}

		Task<GetJobResponse?> GetJobAsync(string jobId, CancellationToken cancellationToken)
		{
			return _jobs.GetOrAdd(jobId, x => new Lazy<Task<GetJobResponse?>>(() => FetchJobAsync(x, cancellationToken))).Value;
		}

		async Task<GetJobResponse?> FetchJobAsync(string jobId, CancellationToken cancellationToken)
		{
			await _semaphore.WaitAsync(cancellationToken);
			try
			{
				using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				timeoutSource.CancelAfter(Timeout);

				// Only the labels (for the index and name check) and the batches (for the per-step state) are needed.
				// Asking for just those spares the server the artifact lookup it does for a full job response.
				GetJobResponse job = await HordeHttpRequest.GetAsync<GetJobResponse>(_hordeHttpClient.HttpClient, $"api/v1/jobs/{jobId}?filter=labels,batches", timeoutSource.Token);
				Interlocked.Increment(ref _jobsFetched);
				return job;
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception ex)
			{
				Interlocked.Increment(ref _jobsFailed);
				Interlocked.CompareExchange(ref _firstError, ex.Message, null);
				return null;
			}
			finally
			{
				_semaphore.Release();
			}
		}
	}
}
