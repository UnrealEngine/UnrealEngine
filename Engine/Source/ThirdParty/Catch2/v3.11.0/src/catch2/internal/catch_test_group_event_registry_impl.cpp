
//              Copyright Catch2 Authors
// Distributed under the Boost Software License, Version 1.0.
//   (See accompanying file LICENSE_1_0.txt or copy at
//        https://www.boost.org/LICENSE_1_0.txt)

// SPDX-License-Identifier: BSL-1.0
#include <catch2/internal/catch_test_group_event_registry_impl.hpp>

namespace Catch {

	TestGroupEventRegistry::~TestGroupEventRegistry() = default;

	const TestGroupHandle& TestGroupEventRegistry::getGroupHandle( std::string const& group ) const {
		auto it = m_groupHandles.find( group );
		if ( it == m_groupHandles.end() ) {
			auto result = m_groupHandles.emplace(group, TestGroupHandle(group));
			return result.first->second;
		}
		return it->second;
	}

	void TestGroupEventRegistry::registerTestGroupEvent(std::string const& group, GroupLifecycleStage const& stage, Detail::unique_ptr<IGroupLifecycleEventInvoker> invoker) {
		IGroupLifecycleEventInvoker* invokerPtr = invoker.get();

		// Move the unique_ptr into our storage to keep it alive
		m_invokers.push_back(CATCH_MOVE(invoker));

		const TestGroupHandle& groupHandle = (stage == GroupLifecycleStage::BeforeGlobal || stage == GroupLifecycleStage::AfterGlobal)
			? this->getGroupHandle(DefaultGroup)
			: this->getGroupHandle(group);

		switch (stage)
		{
		case GroupLifecycleStage::BeforeAllTests:
			groupHandle.setBeforeAllTestsInvoker(invokerPtr);
			break;
		case GroupLifecycleStage::AfterAllTests:
			groupHandle.setAfterAllTestsInvoker(invokerPtr);
			break;
		case GroupLifecycleStage::BeforeEachTest:
			groupHandle.setBeforeEachTestInvoker(invokerPtr);
			break;
		case GroupLifecycleStage::AfterEachTest:
			groupHandle.setAfterEachTestInvoker(invokerPtr);
			break;
		case GroupLifecycleStage::BeforeGlobal:
			groupHandle.setBeforeAllGlobalInvoker(invokerPtr);
			break;
		case GroupLifecycleStage::AfterGlobal:
			groupHandle.setAfterAllGlobalInvoker(invokerPtr);
			break;
		}
	}

} // end namespace Catch
