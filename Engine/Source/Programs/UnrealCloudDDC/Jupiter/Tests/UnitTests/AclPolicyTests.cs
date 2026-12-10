// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Security.Claims;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common;
using Microsoft.AspNetCore.Authorization;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class AclPolicyTests
{
	private static readonly AccessScope s_scope = new(new NamespaceId("namespace"), new BucketId("bucket"));

	[TestMethod]
	[DataRow("*", "other", "", true)]
	[DataRow(" * ", "other", "", false)]
	[DataRow(" * ", "*", "", true)]
	[DataRow(" ROLE ", " role\t", "anything", true)]
	[DataRow(" role = Reader ", " ROLE ", " reader\t", true)]
	[DataRow("role=read=write", "role", "READ=WRITE", true)]
	[DataRow("role=read=write", "role", "read", false)]
	[DataRow("role=", "role", " \t", true)]
	[DataRow("=value", " ", "value", true)]
	[DataRow("", " ", "", true)]
	[DataRow("", "role", "", false)]
	[DataRow("role=reader", "role", "writer", false)]
	[DataRow("role=reader", "other", "reader", false)]
	[DataRow("\u2003role\u2003=\u00a0reader\u00a0", "ROLE", "READER", true)]
	public void ClaimMatchingPreservesText(string expected, string type, string value, bool allowed)
	{
		AclPolicy policy = CreatePolicy(expected);
		ClaimsPrincipal user = new(new ClaimsIdentity(new[] { new Claim(type, value) }));
		AssertResolution(policy, user, s_scope, allowed, allowed ? new[] { expected } : Array.Empty<string>());
	}

	[TestMethod]
	public void ClaimsAreAndedAcrossIdentitiesAndKeepPartialMatches()
	{
		ClaimsPrincipal user = new(new[]
		{
			new ClaimsIdentity(new[] { new Claim("role", "reader") }),
			new ClaimsIdentity(new[] { new Claim("group", "team") }),
		});
		AclPolicy policy = CreatePolicy("*", " ROLE = Reader ", "group");
		AssertResolution(policy, user, s_scope, true, policy.Claims.ToArray());
		policy.Claims.Insert(2, "missing");
		AssertResolution(policy, user, s_scope, false, new[] { "*", " ROLE = Reader " });
		policy.Claims = new List<string> { "group=team" };
		AssertResolution(policy, user, s_scope, true, new[] { "group=team" });
		AssertResolution(policy, new ClaimsPrincipal(), s_scope, false, Array.Empty<string>());
		AssertResolution(CreatePolicy(), new ClaimsPrincipal(), s_scope, true, Array.Empty<string>());
	}

	[TestMethod]
	public void ExposedClaimsAreUsedForResolution()
	{
		AssertResolution(CreatePolicy("virtual=value"), new VirtualClaimsPrincipal(), s_scope, true, new[] { "virtual=value" });
		AssertResolution(CreatePolicy("virtual=value"), new ClaimsPrincipal(new VirtualClaimsIdentity()), s_scope, true, new[] { "virtual=value" });
	}

	[TestMethod]
	public void MatchingChecksAllValuesOfAClaimType()
	{
		ClaimsPrincipal user = new(new[]
		{
			new ClaimsIdentity(new[] { new Claim("groups", "unrelated"), new Claim(" groups ", " TEAM ") }),
			new ClaimsIdentity(new[] { new Claim("groups", "reader"), new Claim("groups", "team") }),
		});
		AssertResolution(CreatePolicy("groups=team", "groups=reader"), user, s_scope, true, new[] { "groups=team", "groups=reader" });
		AssertResolution(CreatePolicy("groups=team", "groups=missing"), user, s_scope, false, new[] { "groups=team" });
	}

	[TestMethod]
	public void NamespaceBucketAndResourceDecisionsArePreserved()
	{
		ClaimsPrincipal user = new();
		AclPolicy policy = CreatePolicy("*");
		policy.Scope = null;
		AssertResolution(policy, user, s_scope, false, Array.Empty<string>());
		policy.Scope = new AclScope
		{
			Namespaces = new() { new AclScopeEntry { Values = new() { "namespace" } } },
			Buckets = new() { new AclScopeEntry { Values = new() { "bucket" } } },
			Resources = new() { new AclResourceScopeEntry { ResourceType = "part", Values = new() { "public" } } },
		};
		AssertResolution(policy, user, s_scope, true, new[] { "*" });
		AssertResolution(policy, user, new AccessScope(new NamespaceId("other")), false, new[] { "*" });
		AssertResolution(policy, user, AccessScope.GlobalScope, false, new[] { "*" });
		AssertResolution(policy, user, new AccessScope(new NamespaceId("namespace")), true, new[] { "*" });
		AssertResolution(policy, user, new AccessScope(new NamespaceId("namespace"), new BucketId("other")), false, new[] { "*" });
		// Resource scope grants independently of bucket scope, but still requires namespace scope.
		AssertResolution(policy, user, new AccessScope(new NamespaceId("namespace"), new BucketId("other"), "PART", "public"), true, new[] { "*" });
		AssertResolution(policy, user, new AccessScope(new NamespaceId("namespace"), new BucketId("bucket"), "part", "private"), false, new[] { "*" });
		AssertResolution(policy, user, new AccessScope(new NamespaceId("namespace"), new BucketId("bucket"), "other", "public"), false, new[] { "*" });
	}

	[TestMethod]
	[DataRow(null, false, "bucket", true)]
	[DataRow(null, true, "bucket", false)]
	[DataRow(null, true, "other", true)]
	[DataRow("^(.*)-suffix$", false, "bucket-suffix", true)]
	[DataRow("^(.*)-suffix$", false, "bucket", false)]
	[DataRow("[", true, "bucket", false)]
	[DataRow("^bucket$", false, "bucket", false)]
	[DataRow("^(buck)(et)$", false, "bucket", false)]
	public void ScopeMatchingPreservesRegexAndInversion(string? regex, bool invert, string scope, bool expected)
	{
		AclScopeEntry entry = new() { Match = regex, Not = invert, Values = new() { "bucket" } };
		Assert.AreEqual(expected, entry.Matches(scope, NullLogger.Instance, "test"));
	}

	[TestMethod]
	public void DiagnosticsPreserveWhitespaceOrderAndFailureOutput()
	{
		AclPolicy policy = CreatePolicy("*", " role = Reader ", "group", "missing", "never-checked");
		ClaimsPrincipal user = new(new ClaimsIdentity(new[] { new Claim("role", "reader"), new Claim("group", "team") }));
		CaptureLogger logger = new();
		Assert.IsFalse(policy.Resolve(user, s_scope, logger, out List<string> matched).Any());
		CollectionAssert.AreEqual(new[] { "*", " role = Reader ", "group" }, matched);
		CollectionAssert.AreEqual(new[]
		{
			"Found wildcard claim in policy 'test'.",
			"Found subset value claim  role   Reader  in policy 'test'.",
			"Found exact claim match group in policy 'test'.",
			"One or more claims was missing for policy 'test'.",
		}, logger.RenderLines());
	}

	[TestMethod]
	public void LegacyClaimMatchingDoesNotTrimWhitespace()
	{
		ClaimsPrincipal user = new(new ClaimsIdentity(new[] { new Claim("role", "Reader") }));
		foreach (string expected in new[] { "*", "ROLE", "role=reader", " role", "role =reader", "role= reader", " * " })
		{
			AclEntry entry = new() { Claims = new() { expected }, Actions = new() { JupiterAclAction.ReadObject } };
			Assert.AreEqual(!expected.Contains(' ', StringComparison.Ordinal), entry.Resolve(user).Any(), expected);
		}
	}

	private static AclPolicy CreatePolicy(params string[] claims) => new()
	{
		Name = "test",
		Claims = claims.ToList(),
		Actions = new() { JupiterAclAction.ReadObject },
		Scope = new AclScope
		{
			Namespaces = new() { new AclScopeEntry { Values = new() { "*" } } },
			Buckets = new() { new AclScopeEntry { Values = new() { "*" } } },
		},
	};

	private static void AssertResolution(AclPolicy policy, ClaimsPrincipal user, AccessScope scope, bool allowed, string[] expectedClaims)
	{
		JupiterAclAction[] expectedActions = allowed ? new[] { JupiterAclAction.ReadObject } : Array.Empty<JupiterAclAction>();
		CollectionAssert.AreEqual(expectedActions, policy.Resolve(user, scope, NullLogger.Instance, out List<string> matched).ToArray());
		CollectionAssert.AreEqual(expectedClaims, matched);
		CollectionAssert.AreEqual(expectedActions, policy.Resolve(user, scope, NullLogger.Instance).ToArray());
		Claim[] userClaims = user.Claims.ToArray();
		CollectionAssert.AreEqual(expectedActions, policy.Resolve(userClaims, scope, NullLogger.Instance, out List<string> snapshotMatches).ToArray());
		CollectionAssert.AreEqual(expectedClaims, snapshotMatches);
		CollectionAssert.AreEqual(expectedActions, policy.Resolve(userClaims, scope, NullLogger.Instance).ToArray());
	}

	[TestMethod]
	public async Task HandlerCombinesPoliciesAndLegacyActionsAndObservesReloadAsync()
	{
		AuthSettings settings = new() { Enabled = true, UseLegacyConfiguration = true, Policies = new() { CreatePolicy("role=reader") } };
		settings.Acls.Add(new AclEntry { Claims = new() { "*" }, Actions = new() { JupiterAclAction.WriteObject } });
		NamespacePolicy nsPolicy = new() { Acls = new() { new AclEntry { Claims = new() { "*" }, Actions = new() { JupiterAclAction.DeleteObject } } } };
		Mock<IOptionsMonitor<AuthSettings>> options = new();
		options.SetupGet(x => x.CurrentValue).Returns(() => settings);
		Mock<INamespacePolicyResolver> resolver = new();
		resolver.Setup(x => x.GetPoliciesForNs(s_scope.Namespace!.Value)).Returns(nsPolicy);
		ScopeAuthorizationHandler handler = new(options.Object, NullLogger<ScopeAuthorizationHandler>.Instance, resolver.Object);
		ClaimsPrincipal user = new(new ClaimsIdentity(new[] { new Claim("role", "reader") }));
		async Task<bool> HasAccessAsync(AccessScope scope, params JupiterAclAction[] actions)
		{
			ScopeAccessRequirement requirement = new();
			AuthorizationHandlerContext context = new(new[] { requirement }, user, new ScopeAccessRequest { AccessScope = scope, Actions = actions });
			await handler.HandleAsync(context);
			return context.HasSucceeded;
		}
		Assert.IsTrue(await HasAccessAsync(s_scope, JupiterAclAction.ReadObject, JupiterAclAction.WriteObject, JupiterAclAction.DeleteObject));
		Assert.IsFalse(await HasAccessAsync(s_scope, JupiterAclAction.ReadObject, JupiterAclAction.AdminAction));
		Assert.IsTrue(await HasAccessAsync(AccessScope.GlobalScope, JupiterAclAction.WriteObject));
		Assert.IsFalse(await HasAccessAsync(AccessScope.GlobalScope, JupiterAclAction.DeleteObject));
		settings.Policies[0].Claims[0] = "role=writer";
		Assert.IsFalse(await HasAccessAsync(s_scope, JupiterAclAction.ReadObject));
		settings = new AuthSettings { Enabled = true, Policies = new() { CreatePolicy("role=reader") } };
		Assert.IsTrue(await HasAccessAsync(s_scope, JupiterAclAction.ReadObject));
		Assert.IsFalse(await HasAccessAsync(s_scope, JupiterAclAction.WriteObject));
	}

	[TestMethod]
	public async Task HandlerSharesClaimsWithinAuthorizationAndRefreshesBetweenChecksAsync()
	{
		AclPolicy readPolicy = CreatePolicy("role=reader");
		AclPolicy writePolicy = CreatePolicy("group=team");
		writePolicy.Actions = new() { JupiterAclAction.WriteObject };
		AuthSettings settings = new() { Enabled = true, UseLegacyConfiguration = false, Policies = new() { readPolicy, writePolicy, CreatePolicy("missing") } };
		Mock<IOptionsMonitor<AuthSettings>> options = new();
		options.SetupGet(x => x.CurrentValue).Returns(settings);
		Mock<INamespacePolicyResolver> resolver = new(MockBehavior.Strict);
		ScopeAuthorizationHandler handler = new(options.Object, NullLogger<ScopeAuthorizationHandler>.Instance, resolver.Object);
		ClaimsIdentity identity = new(new[] { new Claim("role", "reader"), new Claim("group", "team") });
		CountingClaimsPrincipal user = new(identity);
		async Task<bool> HasAccessAsync(ClaimsPrincipal principal)
		{
			ScopeAccessRequirement requirement = new();
			AuthorizationHandlerContext context = new(new[] { requirement }, principal, new ScopeAccessRequest { AccessScope = s_scope, Actions = new[] { JupiterAclAction.ReadObject, JupiterAclAction.WriteObject } });
			await handler.HandleAsync(context);
			return context.HasSucceeded;
		}
		Assert.IsTrue(await HasAccessAsync(user));
		Assert.AreEqual(1, user.EnumerationCount);
		Claim reader = identity.FindFirst("role")!;
		identity.RemoveClaim(reader);
		Assert.IsFalse(await HasAccessAsync(user));
		Assert.AreEqual(2, user.EnumerationCount);
		identity.AddClaim(reader);
		Assert.IsTrue(await HasAccessAsync(user));
		Assert.AreEqual(3, user.EnumerationCount);
		Assert.IsFalse(await HasAccessAsync(new ClaimsPrincipal(new ClaimsIdentity(new[] { new Claim("group", "team") }))));
	}

	[TestMethod]
	public void MatchingIsSafeAcrossConcurrentUsers()
	{
		AclPolicy policy = CreatePolicy(new string(" role = reader ".ToCharArray()));
		Parallel.For(0, 256, i =>
		{
			bool allowed = i % 2 == 0;
			ClaimsPrincipal user = new(new ClaimsIdentity(new[] { new Claim("role", allowed ? "reader" : "writer") }));
			AssertResolution(policy, user, s_scope, allowed, allowed ? policy.Claims.ToArray() : Array.Empty<string>());
		});
	}

	private sealed class VirtualClaimsPrincipal : ClaimsPrincipal
	{
		public override IEnumerable<Claim> Claims => new[] { new Claim("virtual", "value") };
	}

	private sealed class CountingClaimsPrincipal(ClaimsIdentity identity) : ClaimsPrincipal(identity)
	{
		public int EnumerationCount { get; private set; }
		public override IEnumerable<Claim> Claims
		{
			get
			{
				EnumerationCount++;
				foreach (Claim claim in base.Claims)
				{
					yield return claim;
				}
			}
		}
	}

	private sealed class VirtualClaimsIdentity : ClaimsIdentity
	{
		public override IEnumerable<Claim> Claims => new[] { new Claim("virtual", "value") };
	}
}
