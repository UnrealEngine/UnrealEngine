// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolCatalog
	{
		sealed class ActivityContext
		{
			public ToolActivityRecord Record { get; set; }
			public ToolActivityOutcome? Outcome { get; set; }
			public ToolActivityReason Reason { get; set; }
			public ActivityContext(ToolActivityRecord record) => Record = record;
		}

		readonly ToolActivityStore? _activity;
		readonly Dictionary<ToolId, ActivityContext> _activeActivity = new Dictionary<ToolId, ActivityContext>();
		readonly Dictionary<ToolId, ToolActivityRecord> _activityRecovery = new Dictionary<ToolId, ToolActivityRecord>();

		Func<CancellationToken, Task> CreateManagedActivity(Item item, ToolDeploymentInfo target, ToolActivityKind? requestedKind,
			ToolActivityOrigin origin, Func<CancellationToken, Task> action, Guid? operationId = null)
		{
			if (_activity == null || item.Id.ToString().StartsWith("local-", StringComparison.OrdinalIgnoreCase))
			{
				return action;
			}
			ItemState before = GetItemStateSnapshot(item);
			ToolActivityKind kind = requestedKind ?? (before.Current == null ? ToolActivityKind.Install : ToolActivityKind.Update);
			DateTimeOffset now = _activity.UtcNow;
			ActivityContext context = new ActivityContext(new ToolActivityRecord(operationId ?? Guid.NewGuid(), item.Id, kind, origin, now, null, now,
				before.ObservedVersion ?? before.Current?.Version, null, before.MarketplaceSource?.Kind.ToString(), ToolActivityOutcome.Unconfirmed, ToolActivityReason.None));
			TryRecordActivity(context.Record);
			return token => RunManagedActivityAsync(item, target, requestedKind, context, action, token);
		}

		async Task RunManagedActivityAsync(Item item, ToolDeploymentInfo target, ToolActivityKind? requestedKind, ActivityContext context,
			Func<CancellationToken, Task> action, CancellationToken cancellationToken)
		{
			ItemState before = GetItemStateSnapshot(item);
			ToolActivityKind kind = requestedKind ?? (before.Current == null ? ToolActivityKind.Install : ToolActivityKind.Update);
			context.Record = context.Record with { Kind = kind, BeforeVersion = before.ObservedVersion ?? before.Current?.Version };
			lock (_workerThreadLockObject)
			{
				_activeActivity[item.Id] = context;
			}
			TryRecordActivity(context.Record);
			try
			{
				await action(cancellationToken);
			}
			catch (OperationCanceledException)
			{
				context.Outcome = ToolActivityOutcome.Cancelled;
				context.Reason = ToolActivityReason.Cancelled;
				throw;
			}
			catch (Exception)
			{
				context.Outcome = ToolActivityOutcome.Failed;
				context.Reason = ToolActivityReason.OperationFailed;
				throw;
			}
			finally
			{
				ItemState after = GetItemStateSnapshot(item);
				bool uncertain = after.SaveRecovery != null || IsMsiLifecycleBlocked(after);
				bool completed = after.Pending == null && !after.PostInstallPending && String.IsNullOrWhiteSpace(after.LifecycleError)
					&& (kind == ToolActivityKind.Remove ? after.Current == null : after.Current?.Id == target.Id);
				ToolActivityOutcome outcome = uncertain ? ToolActivityOutcome.Unconfirmed
					: context.Outcome ?? (completed ? ToolActivityOutcome.Succeeded : cancellationToken.IsCancellationRequested ? ToolActivityOutcome.Cancelled : ToolActivityOutcome.Failed);
				ToolActivityReason reason = context.Reason != ToolActivityReason.None ? context.Reason
					: uncertain ? after.SaveRecovery != null ? ToolActivityReason.StateSave : ToolActivityReason.ObservationUnavailable
					: outcome == ToolActivityOutcome.Cancelled ? ToolActivityReason.Cancelled
					: outcome == ToolActivityOutcome.Failed ? ToolActivityReason.OperationFailed : ToolActivityReason.None;
				ToolActivityRecord record = context.Record with
				{
					CompletedAtUtc = uncertain ? null : _activity!.UtcNow,
					ObservedAtUtc = _activity!.UtcNow,
					AfterVersion = after.ObservedVersion ?? after.Current?.Version,
					Outcome = outcome,
					Reason = reason,
				};
				lock (_workerThreadLockObject)
				{
					_activeActivity.Remove(item.Id);
					if (after.SaveRecovery != null)
					{
						_activityRecovery[item.Id] = record;
					}
				}
				TryRecordActivity(record);
			}
		}

		void MarkActivity(Item item, ToolActivityOutcome outcome, ToolActivityReason reason)
		{
			lock (_workerThreadLockObject)
			{
				if (_activeActivity.TryGetValue(item.Id, out ActivityContext? context))
				{
					context.Outcome = outcome;
					context.Reason = reason;
				}
			}
		}

		void ResolveActivityRecovery(Item item, bool cleanupFailed)
		{
			ToolActivityRecord? record;
			ItemState state;
			lock (_workerThreadLockObject)
			{
				state = item._state;
				if (state.SaveRecovery != null || !_activityRecovery.Remove(item.Id, out record))
				{
					return;
				}
			}
			bool completed = !state.PostInstallPending && state.Pending is not { Failed: true } && !IsMsiLifecycleBlocked(state);
			TryRecordActivity(record with
			{
				AfterVersion = state.ObservedVersion ?? state.Current?.Version,
				CompletedAtUtc = cleanupFailed ? null : _activity?.UtcNow,
				ObservedAtUtc = _activity?.UtcNow ?? DateTimeOffset.UtcNow,
				Outcome = cleanupFailed ? ToolActivityOutcome.Unconfirmed : completed ? ToolActivityOutcome.Succeeded : ToolActivityOutcome.Failed,
				Reason = cleanupFailed ? ToolActivityReason.Cleanup : completed ? ToolActivityReason.None : ToolActivityReason.OperationFailed,
			});
		}

		void RecordExternalActivity(Item item, bool newOperation = false, ExternalToolOperation? committedOperation = null)
		{
			if (_activity == null)
			{
				return;
			}
			ItemState state = GetItemStateSnapshot(item);
			if (state.ExternalOperation is not ExternalToolOperation operation)
			{
				return;
			}
			ToolActivityRecord? previous = _activity.GetRecords(item.Id).FirstOrDefault(record => record.OperationId == operation.Id);
			// A loaded owner operation only updates a matching retained history entry. It cannot invent earlier history.
			if (!newOperation && previous == null)
			{
				return;
			}
			if (previous?.Outcome == ToolActivityOutcome.Succeeded && operation.Status == ExternalToolOperationStatus.Completed)
			{
				return;
			}
			DateTimeOffset now = _activity.UtcNow;
			ToolActivityOutcome outcome = operation.Status switch
			{
				ExternalToolOperationStatus.Completed when operation == committedOperation => ToolActivityOutcome.Succeeded,
				ExternalToolOperationStatus.Failed => ToolActivityOutcome.Failed,
				ExternalToolOperationStatus.Deferred => ToolActivityOutcome.Cancelled,
				ExternalToolOperationStatus.HandoffOpened => ToolActivityOutcome.HandoffOpened,
				_ => ToolActivityOutcome.Unconfirmed,
			};
			ToolActivityReason reason = outcome == ToolActivityOutcome.Failed ? ToolActivityReason.OperationFailed
				: operation.Status == ExternalToolOperationStatus.Deferred ? ToolActivityReason.Validation
				: outcome == ToolActivityOutcome.Succeeded ? ToolActivityReason.None
				: operation.Status == ExternalToolOperationStatus.Completed ? ToolActivityReason.StateSave : ToolActivityReason.ObservationUnavailable;
			TryRecordActivity(new ToolActivityRecord(operation.Id, item.Id,
				operation.Kind switch
				{
					ExternalToolOperationKind.Install => ToolActivityKind.OwnerInstall,
					ExternalToolOperationKind.Update => ToolActivityKind.Update,
					_ => ToolActivityKind.OwnerRemove,
				},
				previous?.Origin ?? (operation.IsAutomaticUpdate ? ToolActivityOrigin.Automatic : newOperation ? ToolActivityOrigin.User : ToolActivityOrigin.Unknown), previous?.StartedAtUtc ?? operation.RequestedAt,
				outcome is ToolActivityOutcome.Succeeded or ToolActivityOutcome.Failed or ToolActivityOutcome.Cancelled ? previous?.Outcome == outcome ? previous.CompletedAtUtc : now : null, now,
				previous?.BeforeVersion ?? (newOperation ? state.ExternalObservation?.Version : null), state.ExternalObservation?.Version,
				state.MarketplaceSource?.Kind.ToString(), outcome, reason));
		}

		void RecordCommittedExternalActivity(IReadOnlyDictionary<ToolId, ExternalToolOperation> savedOperations)
		{
			foreach (KeyValuePair<ToolId, ExternalToolOperation> saved in savedOperations)
			{
				Item? item;
				lock (_workerThreadLockObject)
				{
					_items.TryGetValue(saved.Key, out item);
				}
				if (item != null)
				{
					RecordExternalActivity(item, committedOperation: saved.Value);
				}
			}
		}

		void TryRecordActivity(ToolActivityRecord record)
		{
			try
			{
				_activity?.Record(record);
			}
			catch (Exception exception)
			{
				_logger.LogWarning(exception, "Unable to record local activity for {ToolId}", record.ToolId);
			}
		}
	}
}
