// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Horde.Acls;
using HordeServer.Acls;

namespace HordeServer.Authentication
{
	/// <summary>
	/// A role that grants claims to principals authenticated by an external issuer. ACL entries match the role through the
	/// http://epicgames.com/ue/horde/external-role claim, whose value is the role id.
	/// </summary>
	public class ExternalRoleConfig
	{
		/// <summary>
		/// Actions that a principal from an external issuer must never be granted, in any scope. They let their holder create a
		/// credential that outlives the external token and cannot be revoked by the issuer (a bearer token, a service account, an
		/// agent or agent session), act as another principal (impersonation), steer which agents run work (agent and pool changes),
		/// change what other principals may do or how builds are configured (projects, streams, replicators), broadcast notices,
		/// write to storage, upload or delete software and tools, read secrets, or use the administrator and debug actions. Names are
		/// used because most of these actions are defined by plugins that the server does not reference.
		/// </summary>
		public static IReadOnlyList<AclAction> ReservedActions { get; } = new AclAction[]
		{
			new AclAction("IssueBearerToken"),
			new AclAction("IssueExtendedBearerToken"),
			new AclAction("AdminRead"),
			new AclAction("AdminWrite"),
			new AclAction("CreateAccount"),
			new AclAction("UpdateAccount"),
			new AclAction("CreateSession"),
			new AclAction("CreateAgent"),
			new AclAction("CreateWorkstationAgent"),
			new AclAction("UpdateAgent"),
			new AclAction("DeleteAgent"),
			new AclAction("CreatePool"),
			new AclAction("UpdatePool"),
			new AclAction("DeletePool"),
			new AclAction("DeleteAccount"),
			new AclAction("Impersonate"),
			new AclAction("CreateProject"),
			new AclAction("UpdateProject"),
			new AclAction("DeleteProject"),
			new AclAction("CreateStream"),
			new AclAction("UpdateStream"),
			new AclAction("DeleteStream"),
			new AclAction("UpdateReplicator"),
			new AclAction("UploadTool"),
			new AclAction("UploadSoftware"),
			new AclAction("DeleteSoftware"),
			new AclAction("CreateNotice"),
			new AclAction("UpdateNotice"),
			new AclAction("DeleteNotice"),
			new AclAction("WriteBlobs"),
			new AclAction("WriteRefs"),
			new AclAction("DeleteRefs"),
			new AclAction("WriteAliases"),
			new AclAction("DeleteAliases"),
			new AclAction("ViewSecret"),
			new AclAction("Debug"),
		};

		/// <summary>
		/// Unique identifier for the role
		/// </summary>
		public string Id { get; set; } = String.Empty;

		/// <summary>
		/// Description of what the role is for
		/// </summary>
		public string? Description { get; set; }

		/// <summary>
		/// Team or person accountable for the role and its members
		/// </summary>
		public string Owner { get; set; } = String.Empty;

		/// <summary>
		/// Additional claims granted to members, for example the claims of a service account being migrated. Of Horde's own claim
		/// types only role, group, perforce-user and service-account are allowed, since Horde reads the others directly. Neither the
		/// admin claim nor a claim that an ACL entry uses to grant one of <see cref="ReservedActions"/> is allowed.
		/// </summary>
		public List<AclClaimConfig> Claims { get; set; } = new List<AclClaimConfig>();

		/// <summary>
		/// External subjects that hold this role, in the form "{prefix}:{subject}" (see <see cref="ExternalIssuerConfig.SubjectPrefix"/>)
		/// </summary>
		public List<string> Members { get; set; } = new List<string>();
	}
}
