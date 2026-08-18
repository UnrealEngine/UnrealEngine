// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.UnitTests
{
	[TestClass]
	public class DataStoreStartupHydrationTest
	{
		private const string OptedInNamespace = "test-speculative-hydration";
		private const string UnknownNamespace = "test-namespace-with-no-policy";

		private static readonly ILogger s_logger = NullLogger<DataStoreTableLogService>.Instance;

		[TestMethod]
		public void BlobAndCidAreAlwaysHydratedAtStartup()
		{
			// only 256 small prefixes per keyspace and needed resident for fast lookups, so hydrated whatever the policy says
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = false };

			Assert.IsTrue(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Blob, globalEnabled: true, policy));
			Assert.IsTrue(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Cid, globalEnabled: true, policy));
		}

		[TestMethod]
		public void BlobAndCidIgnoreTheGlobalKillSwitch()
		{
			// the kill switch reverts speculative Ref hydration only, it must not stop hydrating blob and cid
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true };

			Assert.IsTrue(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Blob, globalEnabled: false, policy));
			Assert.IsTrue(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Cid, globalEnabled: false, policy));
		}

		[TestMethod]
		public void RefIsNotHydratedAtStartupByDefault()
		{
			NamespacePolicy policy = new NamespacePolicy();

			Assert.IsFalse(policy.SpeculativelyHydrateOnStartup, "the option has to default to off so that adding it changes nothing until a namespace opts in");
			Assert.IsFalse(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Ref, globalEnabled: true, policy));
		}

		[TestMethod]
		public void RefIsHydratedAtStartupWhenOptedIn()
		{
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true };

			Assert.IsTrue(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Ref, globalEnabled: true, policy));
		}

		[TestMethod]
		public void GlobalKillSwitchOverridesTheNamespaceOptIn()
		{
			// on-call reverts this feature with one env var rather than one values edit per namespace
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true };

			Assert.IsFalse(DataStoreTableLogService.ShouldSpeculativelyHydrate(TableType.Ref, globalEnabled: false, policy));
		}

		[TestMethod]
		public void UnknownTableTypeThrows()
		{
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true };

			Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => DataStoreTableLogService.ShouldSpeculativelyHydrate((TableType)0x7f, globalEnabled: true, policy));
		}

		[TestMethod]
		public void SpeculativeHydrationOptInDisablesDehydration()
		{
			// The opt-in has to win: a speculative hydration never runs BeginOperation, so the idle timer still reads from the
			// partition's construction time and the first dehydration poll could evict partitions that never served a request.
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true, DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, speculativeHydrationEnabled: true, policy, out _));
		}

		[TestMethod]
		public void DehydrationStillAppliesWithoutTheOptIn()
		{
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = false, DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			Assert.IsTrue(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, speculativeHydrationEnabled: true, policy, out TimeSpan idleThreshold));
			Assert.AreEqual(TimeSpan.FromMinutes(15), idleThreshold);
		}

		[TestMethod]
		public void GlobalKillSwitchRestoresDehydration()
		{
			// the kill switch has to be a complete revert - without the namespace's own DehydrationIdleThreshold back, a
			// rollback leaves partitions resident forever with none of the benefit
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true, DehydrationIdleThreshold = TimeSpan.FromMinutes(15) };

			Assert.IsTrue(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, speculativeHydrationEnabled: false, policy, out TimeSpan idleThreshold));
			Assert.AreEqual(TimeSpan.FromMinutes(15), idleThreshold);
		}

		[TestMethod]
		public void ExplicitNeverDehydrateStillWinsWithTheKillSwitchOn()
		{
			// a threshold of zero means "never dehydrate this namespace" on its own merits and has nothing to do with this feature
			NamespacePolicy policy = new NamespacePolicy { SpeculativelyHydrateOnStartup = true, DehydrationIdleThreshold = TimeSpan.Zero };

			Assert.IsFalse(DataStoreTableLogService.ShouldDehydratePartition(TableType.Ref, globalEnabled: true, speculativeHydrationEnabled: false, policy, out _));
		}

		[TestMethod]
		public void MissingNamespacePolicyIsSkippedRatherThanThrowing()
		{
			// The reconcile runs inside host.Start(), so a keyspace with no policy - a stale local directory, which the local only
			// pass enumerates from raw directory names - must mean "do not hydrate" rather than a throw that crash loops the pod.
			INamespacePolicyResolver resolver = CreateResolverWithoutWildcard(new Dictionary<string, NamespacePolicy>
			{
				{ OptedInNamespace, new NamespacePolicy { SpeculativelyHydrateOnStartup = true } },
			});

			// guard the guard: with a "*" policy present this test would pass without exercising anything
			Assert.ThrowsExactly<NamespaceNotFoundException>(() => resolver.GetPoliciesForNs(new NamespaceId(UnknownNamespace)));

			Assert.IsFalse(DataStoreTableLogService.ShouldHydratePrefix(TableType.Ref, new KeyspaceId(UnknownNamespace), resolver, speculativeHydrationEnabled: true, s_logger));
			Assert.IsTrue(DataStoreTableLogService.ShouldHydratePrefix(TableType.Ref, new KeyspaceId(OptedInNamespace), resolver, speculativeHydrationEnabled: true, s_logger));
		}

		[TestMethod]
		public void BlobAndCidNeverResolveANamespacePolicy()
		{
			// Blob and Cid keyspaces are storage pools rather than namespaces, so resolving a namespace policy for one would
			// either throw or, when a "*" policy exists, silently return the wildcard.
			Mock<INamespacePolicyResolver> resolver = new Mock<INamespacePolicyResolver>(MockBehavior.Strict);

			Assert.IsTrue(DataStoreTableLogService.ShouldHydratePrefix(TableType.Blob, new KeyspaceId("epic"), resolver.Object, speculativeHydrationEnabled: true, s_logger));
			Assert.IsTrue(DataStoreTableLogService.ShouldHydratePrefix(TableType.Cid, new KeyspaceId("epic"), resolver.Object, speculativeHydrationEnabled: false, s_logger));

			resolver.Verify(r => r.GetPoliciesForNs(It.IsAny<NamespaceId>()), Times.Never);
		}

		/// <summary>
		/// Builds the real <see cref="NamespacePolicyResolver"/> with auth enabled, so no catch-all "*" policy is injected -
		/// Epic's real values files contain none either. With auth disabled, as appsettings.Testing.json has it, the wildcard
		/// makes NamespaceNotFoundException unreachable.
		/// </summary>
		private static INamespacePolicyResolver CreateResolverWithoutWildcard(Dictionary<string, NamespacePolicy> policies)
		{
			return new NamespacePolicyResolver(
				CreateOptionsMonitor(new NamespaceSettings { Policies = policies }),
				CreateOptionsMonitor(new AuthSettings { Enabled = true }));
		}

		private static IOptionsMonitor<T> CreateOptionsMonitor<T>(T value) where T : class
		{
			Mock<IOptionsMonitor<T>> monitor = new Mock<IOptionsMonitor<T>>();
			monitor.SetupGet(m => m.CurrentValue).Returns(value);
			return monitor.Object;
		}
	}
}
