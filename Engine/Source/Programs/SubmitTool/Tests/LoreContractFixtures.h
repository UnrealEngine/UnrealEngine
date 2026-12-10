// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Written by the "[.LoreContractRecord]" case of LoreContractTest.cpp; re-record rather than edit.
// Recorded with Lore SDK 0.12.1-nightly. Names, users and depot paths are replaced by neutral values.

#if WITH_LOW_LEVEL_TESTS

#include "CoreMinimal.h"

namespace LoreContractFixtures
{
	inline const TCHAR* const Status =
		TEXT(R"json({
	"edit":"Sandbox/fixtures/v_pass.ini",
	"add":"Sandbox/fixtures/contract_added.txt",
	"delete":"Sandbox/fixtures/v_timeout.ini",
	"calls": [
		{"key":"unscoped","status":0,"success":true,"errors":[],"events":[{"tag":"repository_status_revision","repository":"00000000000000000000000000000001","branch":"00000000000000000000000000000002","branch_name":"user/feature","revision":"0000000000000000000000000000000000000000000000000000000000000001","revision_number":"1000","revision_staged":"0000000000000000000000000000000000000000000000000000000000000004","revision_merged":"0000000000000000000000000000000000000000000000000000000000000000","revision_merged_parent_branch":"0000000000000000000000000000000000000000000000000000000000000000","revision_local":"0000000000000000000000000000000000000000000000000000000000000001","revision_local_number":"1000","revision_remote":"0000000000000000000000000000000000000000000000000000000000000001","revision_remote_number":"1000","is_local_ahead":false,"is_remote_ahead":false,"remote_available":true,"remote_authorized":true,"remote_branch_exist":true}]},
		{"key":"scanned","status":0,"success":true,"errors":[],"events":[{"tag":"repository_status_revision","repository":"00000000000000000000000000000001","branch":"00000000000000000000000000000002","branch_name":"user/feature","revision":"0000000000000000000000000000000000000000000000000000000000000001","revision_number":"1000","revision_staged":"0000000000000000000000000000000000000000000000000000000000000004","revision_merged":"0000000000000000000000000000000000000000000000000000000000000000","revision_merged_parent_branch":"0000000000000000000000000000000000000000000000000000000000000000","revision_local":"0000000000000000000000000000000000000000000000000000000000000001","revision_local_number":"1000","revision_remote":"0000000000000000000000000000000000000000000000000000000000000001","revision_remote_number":"1000","is_local_ahead":false,"is_remote_ahead":false,"remote_available":true,"remote_authorized":true,"remote_branch_exist":true},
			{"tag":"repository_status_file","path":"Sandbox/fixtures/v_pass.ini","size":"194","action":"0","type":"1","flag_staged":false,"flag_merged":false,"flag_conflict":false,"flag_conflict_unresolved":false,"flag_conflict_automerged":false,"flag_conflict_mine":false,"flag_conflict_theirs":false,"flag_dirty":true,"from_path":""},
			{"tag":"repository_status_file","path":"Sandbox/fixtures/v_timeout.ini","size":"0","action":"2","type":"1","flag_staged":false,"flag_merged":false,"flag_conflict":false,"flag_conflict_unresolved":false,"flag_conflict_automerged":false,"flag_conflict_mine":false,"flag_conflict_theirs":false,"flag_dirty":true,"from_path":""},
			{"tag":"repository_status_file","path":"Sandbox/fixtures/contract_added.txt","size":"13","action":"1","type":"1","flag_staged":false,"flag_merged":false,"flag_conflict":false,"flag_conflict_unresolved":false,"flag_conflict_automerged":false,"flag_conflict_mine":false,"flag_conflict_theirs":false,"flag_dirty":true,"from_path":""}]}
	]
})json")
		;

	inline const TCHAR* const RevisionInfo =
		TEXT(R"json({
	"revision_hash":"0000000000000000000000000000000000000000000000000000000000000001",
	"diff_file_count":"33",
	"title":"Example change title",
	"calls": [
		{"key":"revision","status":0,"success":true,"errors":[],"events":[{"tag":"revision_info","repository":"00000000000000000000000000000001","revision":"0000000000000000000000000000000000000000000000000000000000000001","revision_number":"1000","parent_first":"0000000000000000000000000000000000000000000000000000000000000008","parent_other":"0000000000000000000000000000000000000000000000000000000000000000"},
			{"tag":"metadata","key":"branch","value_type":"3","value_numeric":"0"},
			{"tag":"metadata","key":"timestamp","value_type":"5","value_numeric":"1794570009250"},
			{"tag":"metadata","key":"message","value_type":"6","value":"Example change title\n\nExample body.\n\n#rb none\n#jira none"},
			{"tag":"metadata","key":"created-by","value_type":"6","value":"test-user"},
			{"tag":"metadata","key":"committed-by","value_type":"6","value":"test-user"},
			{"tag":"revision_info_delta","path":"Engine","size":"176174153007","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source","size":"45065825115","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs","size":"340842","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Restricted","size":"62216897254","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Restricted","size":"56466405050","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
)json")
		TEXT(R"json(			{"tag":"revision_info_delta","path":"Engine/Restricted/Programs","size":"110093192","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs","size":"772588786","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer","size":"1550016041","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs/SubmitTool","size":"304229","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs/SubmitTool/Config","size":"16975","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs/SubmitTool/Config/Lore","size":"3308","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs/SubmitTool/Script","size":"155495","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox","size":"135077","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/fixtures","size":"5297","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/scenarios","size":"46805","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/scenarios/lore_commit.json","size":"14201","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/scenarios/lore_tracked.json","size":"7502","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/fixtures/v_official_anchored.ini","size":"436","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/fixtures/lore_depot_prefix_empty.ini","size":"180","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/scenarios/config.json","size":"5330","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Programs/SubmitTool/Config/Lore/SubmitTool.ini","size":"3071","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/README.md","size":"14319","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/scenarios/provider.json","size":"4477","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Sandbox/run_scenarios.py","size":"68656","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Restricted/Programs/Tool","size":"41302799","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
)json")
		TEXT(R"json(			{"tag":"revision_info_delta","path":"Engine/Restricted/Programs/Tool/Config","size":"124256","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Restricted/Programs/Tool/Config/Lore","size":"4797","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Restricted/Programs/Tool/Config/Lore/SubmitTool.ini","size":"4612","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore","size":"238672","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private","size":"102017","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public","size":"124964","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public/CommandLine","size":"14344","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public/Parameters","size":"10632","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private/CommandLine","size":"20793","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private/Configuration","size":"6103","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private/Configuration/Configuration.cpp","size":"6103","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private/CommandLine/SubmitToolProviderSelector.cpp","size":"3213","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public/CommandLine/SubmitToolProviderSelector.h","size":"2230","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public/Parameters/SubmitToolParameters.h","size":"10632","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Public/CommandLine/CmdLineParameters.h","size":"11170","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Developer/SubmitToolCore/Private/CommandLine/CmdLineParameters.cpp","size":"17580","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool","size":"1607968","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private","size":"1243283","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests","size":"352585","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
)json")
		TEXT(R"json(			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore","size":"125610","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreOfficialBranch.cpp","size":"11046","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests/LoreOfficialBranchTest.cpp","size":"20684","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreWorkspace.cpp","size":"1649","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests/LoreSeamTest.cpp","size":"10457","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/CrowdReviewService.h","size":"7294","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreWorkspace.h","size":"1015","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreOfficialBranch.h","size":"5274","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreChangelistService.cpp","size":"38472","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/CrowdReviewService.cpp","size":"24563","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests/LoreSubmitGateTest.cpp","size":"20849","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests/LoreChangelistServiceTest.cpp","size":"9273","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/HeadlessValidate.cpp","size":"35834","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Tests/ProviderSelectorTest.cpp","size":"9656","action":"1","flag_modify":false,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Models","size":"85383","action":"0","flag_modify":false,"flag_merged":false,"flag_file":false,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Lore/LoreChangelistService.h","size":"13992","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Models/ModelInterface.cpp","size":"66545","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/SubmitToolApp.cpp","size":"18045","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""},
			{"tag":"revision_info_delta","path":"Engine/Source/Programs/SubmitTool/Private/Models/ModelInterface.h","size":"18838","action":"0","flag_modify":true,"flag_merged":false,"flag_file":true,"from_path":""}]},
)json")
		TEXT(R"json(		{"key":"missing","status":79,"success":false,"errors":["Not found"],"events":[]}
	]
})json")
		;

	inline const TCHAR* const Branches =
		TEXT(R"json({
	"start_branch":"user/feature-tests",
	"chain":"user/feature-tests -> user/feature -> user/integration -> main",
	"missing_branch":"contract/no-such-branch",
	"official_branch":"main",
	"official_stream":"//Project/Main",
	"official_depot_root":"//Project/Main/",
	"calls": [
		{"key":"info:user/feature-tests","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000003","name":"user/feature-tests","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000002","parent":"00000000000000000000000000000002","branch_point":"0000000000000000000000000000000000000000000000000000000000000005","creator":"recorded-user","created":"1794536857479","archived":false}]},
		{"key":"info:00000000000000000000000000000003","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000003","name":"user/feature-tests","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000002","parent":"00000000000000000000000000000002","branch_point":"0000000000000000000000000000000000000000000000000000000000000005","creator":"recorded-user","created":"1794536857479","archived":false}]},
		{"key":"metadata:user/feature-tests:p4-stream","status":0,"success":true,"errors":[],"events":[]},
		{"key":"metadata:user/feature-tests:p4-depot-path","status":0,"success":true,"errors":[],"events":[]},
		{"key":"info:user/feature","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000002","name":"user/feature","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000001","latest_remote":"0000000000000000000000000000000000000000000000000000000000000001","parent":"00000000000000000000000000000004","branch_point":"0000000000000000000000000000000000000000000000000000000000000003","creator":"recorded-user","created":"1794536366596","archived":false}]},
		{"key":"info:00000000000000000000000000000002","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000002","name":"user/feature","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000001","latest_remote":"0000000000000000000000000000000000000000000000000000000000000001","parent":"00000000000000000000000000000004","branch_point":"0000000000000000000000000000000000000000000000000000000000000003","creator":"recorded-user","created":"1794536366596","archived":false}]},
		{"key":"metadata:user/feature:p4-stream","status":0,"success":true,"errors":[],"events":[]},
		{"key":"metadata:user/feature:p4-depot-path","status":0,"success":true,"errors":[],"events":[]},
		{"key":"info:user/integration","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000004","name":"user/integration","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000003","parent":"00000000000000000000000000000005","branch_point":"0000000000000000000000000000000000000000000000000000000000000006","creator":"recorded-user","created":"1793841541884","archived":false}]},
		{"key":"info:00000000000000000000000000000004","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000004","name":"user/integration","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000003","parent":"00000000000000000000000000000005","branch_point":"0000000000000000000000000000000000000000000000000000000000000006","creator":"recorded-user","created":"1793841541884","archived":false}]},
)json")
		TEXT(R"json(		{"key":"metadata:user/integration:p4-stream","status":0,"success":true,"errors":[],"events":[]},
		{"key":"metadata:user/integration:p4-depot-path","status":0,"success":true,"errors":[],"events":[]},
		{"key":"info:main","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000005","name":"main","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000007","parent":"00000000000000000000000000000000","branch_point":"0000000000000000000000000000000000000000000000000000000000000000","creator":"recorded-user","created":"1728567456188","archived":false}]},
		{"key":"info:00000000000000000000000000000005","status":0,"success":true,"errors":[],"events":[{"tag":"branch_info","id":"00000000000000000000000000000005","name":"main","category":"","latest":"0000000000000000000000000000000000000000000000000000000000000000","latest_remote":"0000000000000000000000000000000000000000000000000000000000000007","parent":"00000000000000000000000000000000","branch_point":"0000000000000000000000000000000000000000000000000000000000000000","creator":"recorded-user","created":"1728567456188","archived":false}]},
		{"key":"metadata:main:p4-stream","status":0,"success":true,"errors":[],"events":[{"tag":"metadata","key":"p4-stream","value_type":"6","value":"//Project/Main"}]},
		{"key":"metadata:main:p4-depot-path","status":0,"success":true,"errors":[],"events":[{"tag":"metadata","key":"p4-depot-path","value_type":"6","value":"//Project/Main"}]},
		{"key":"info:contract/no-such-branch","status":79,"success":false,"errors":["Not found"],"events":[]}
	]
})json")
		;

	inline const TCHAR* const ReviewList =
		TEXT(R"json({
	"changeRequests": [
		{
			"id": "01a1d307-8a52-71ea-aed6-e09894e7f35e",
			"repositoryId": "00000000000000000000000000000001",
			"sequence": "1040",
			"title": "[EMA TEST] authprobe edit",
			"state": "CHANGE_REQUEST_STATE_OPEN",
			"compare":
			{
				"branchId": "00000000000000000000000000000003",
				"branchName": "user/feature-tests",
				"headRevisionId": "0000000000000000000000000000000000000000000000000000000000000004"
			},
			"base":
			{
				"branchId": "00000000000000000000000000000002",
				"branchName": "user/feature",
				"headRevisionId": "0000000000000000000000000000000000000000000000000000000000000005"
			},
			"authorUserId": "test-user",
			"createTime": "2026-11-13T03:50:49.170Z",
			"updateTime": "2026-11-20T01:47:56.480Z",
			"checks":
			{
				"computeTime": "2026-11-17T19:07:09.098Z",
				"compareRevisionId": "0000000000000000000000000000000000000000000000000000000000000004",
				"baseRevisionId": "0000000000000000000000000000000000000000000000000000000000000005",
				"ruleChecks": [
					{
						"type": "RULE_CHECK_TYPE_STATUS",
						"state": "CHECK_STATE_PASSED"
					},
					{
						"type": "RULE_CHECK_TYPE_APPROVALS",
						"state": "CHECK_STATE_FAILED",
						"count": 0,
						"countMin": 1
					},
					{
						"type": "RULE_CHECK_TYPE_MANDATORY_APPROVALS",
						"state": "CHECK_STATE_PASSED",
						"count": 0,
						"countMin": 0
					},
					{
						"type": "RULE_CHECK_TYPE_REJECTIONS",
						"state": "CHECK_STATE_PASSED",
						"count": 0,
						"countMax": 0
					},
					{
						"type": "RULE_CHECK_TYPE_CONFLICTS",
						"state": "CHECK_STATE_FAILED",
						"count": 1,
						"countMax": 0
					},
					{
						"type": "RULE_CHECK_TYPE_WORKFLOWS",
						"state": "CHECK_STATE_PASSED",
						"count": 0,
						"countMin": 0,
						"countOutstanding": 0,
						"countFailed": 0
					},
					{
						"type": "RULE_CHECK_TYPE_BRANCHES_EXIST",
						"state": "CHECK_STATE_PASSED"
					}
				]
			},
			"type": "CHANGE_REQUEST_TYPE_DEFAULT"
		}
	],
	"totalSize": 1
})json")
		;

	inline const TCHAR* const ReviewInfo =
		TEXT(R"json({
	"changeRequest":
	{
		"id": "01a1d307-8a52-71ea-aed6-e09894e7f35e",
		"repositoryId": "00000000000000000000000000000001",
		"sequence": "1040",
		"title": "[EMA TEST] authprobe edit",
		"description": "Third commit by the Lore E2E harness on the test branch; updates the existing change request.\n#rb none\n#jira none\n#submittool SubmitTool-Source-Development-8.0.0.NoCL",
		"state": "CHANGE_REQUEST_STATE_OPEN",
		"compare":
		{
			"branchId": "00000000000000000000000000000003",
			"branchName": "user/feature-tests",
			"headRevisionId": "0000000000000000000000000000000000000000000000000000000000000004"
		},
		"base":
		{
			"branchId": "00000000000000000000000000000002",
			"branchName": "user/feature",
			"headRevisionId": "0000000000000000000000000000000000000000000000000000000000000005"
		},
		"authorUserId": "test-user",
		"createTime": "2026-11-13T03:50:49.170Z",
		"checks":
		{
			"computeTime": "2026-11-17T19:07:09.098Z",
			"compareRevisionId": "0000000000000000000000000000000000000000000000000000000000000004",
			"baseRevisionId": "0000000000000000000000000000000000000000000000000000000000000005",
			"ruleChecks": [
				{
					"type": "RULE_CHECK_TYPE_STATUS",
					"state": "CHECK_STATE_PASSED"
				},
				{
					"type": "RULE_CHECK_TYPE_APPROVALS",
					"state": "CHECK_STATE_FAILED",
					"count": 0,
					"countMin": 1
				},
				{
					"type": "RULE_CHECK_TYPE_MANDATORY_APPROVALS",
					"state": "CHECK_STATE_PASSED",
					"count": 0,
					"countMin": 0
				},
				{
					"type": "RULE_CHECK_TYPE_REJECTIONS",
					"state": "CHECK_STATE_PASSED",
					"count": 0,
					"countMax": 0
				},
				{
					"type": "RULE_CHECK_TYPE_CONFLICTS",
					"state": "CHECK_STATE_FAILED",
					"count": 1,
					"countMax": 0
				},
				{
					"type": "RULE_CHECK_TYPE_WORKFLOWS",
					"state": "CHECK_STATE_PASSED",
					"count": 0,
					"countMin": 0,
					"countOutstanding": 0,
					"countFailed": 0
				},
				{
					"type": "RULE_CHECK_TYPE_BRANCHES_EXIST",
					"state": "CHECK_STATE_PASSED"
				}
			]
		},
		"branchPointRevisionId": "0000000000000000000000000000000000000000000000000000000000000006",
		"updateTime": "2026-11-20T01:47:56.480Z",
		"type": "CHANGE_REQUEST_TYPE_DEFAULT"
	}
})json")
		;

	inline const TCHAR* const ReviewNotes =
		TEXT(R"json({
	"sequence":"1040",
	"base":"user/feature",
	"compare":"user/feature-tests",
	"base_id":"00000000000000000000000000000002",
	"compare_id":"00000000000000000000000000000003",
	"calls": [
	]
})json")
		;
}

#endif // WITH_LOW_LEVEL_TESTS
