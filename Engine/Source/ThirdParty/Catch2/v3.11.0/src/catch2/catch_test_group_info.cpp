
//              Copyright Catch2 Authors
// Distributed under the Boost Software License, Version 1.0.
//   (See accompanying file LICENSE_1_0.txt or copy at
//        https://www.boost.org/LICENSE_1_0.txt)

// SPDX-License-Identifier: BSL-1.0
#include <catch2/catch_test_group_info.hpp>
#include <catch2/internal/catch_enforce.hpp>

namespace Catch {

    void TestGroupHandle::setBeforeAllTestsInvoker(IGroupLifecycleEventInvoker* beforeAllTestsInvoker) const {
        if (!m_beforeAllTestsInvoker)
        {
            m_beforeAllTestsInvoker = beforeAllTestsInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("Before all tests handler already set for group " << m_group);
        }
    }

    void TestGroupHandle::setAfterAllTestsInvoker(IGroupLifecycleEventInvoker* afterAllTestsInvoker) const {
        if (!m_afterAllTestsInvoker)
        {
            m_afterAllTestsInvoker = afterAllTestsInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("After all tests handler already set for group " << m_group);
        }
    }

    void TestGroupHandle::setBeforeEachTestInvoker(IGroupLifecycleEventInvoker* beforeEachTestInvoker) const {
        if (!m_beforeEachTestInvoker)
        {
            m_beforeEachTestInvoker = beforeEachTestInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("Before each test handler already set for group " << m_group);
        }
    }

    void TestGroupHandle::setAfterEachTestInvoker(IGroupLifecycleEventInvoker* afterEachTestInvoker) const {
        if (!m_afterEachTestInvoker)
        {
            m_afterEachTestInvoker = afterEachTestInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("After each test handler already set for group " << m_group);
        }
    }

	void TestGroupHandle::setBeforeAllGlobalInvoker(IGroupLifecycleEventInvoker* beforeAllGlobalInvoker) const {
        if (!m_beforeAllGlobalInvoker)
        {
            m_beforeAllGlobalInvoker = beforeAllGlobalInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("Before all global handler already set.");
        }
    }

    void TestGroupHandle::setAfterAllGlobalInvoker(IGroupLifecycleEventInvoker* afterAllGlobalInvoker) const {
        if (!m_afterAllGlobalInvoker)
        {
            m_afterAllGlobalInvoker = afterAllGlobalInvoker;
        }
        else
        {
            CATCH_RUNTIME_ERROR("After all global handler already set.");
        }
    }

    void TestGroupHandle::invokeBeforeAllTestsEvent() const {
		if (m_beforeAllTestsInvoker && !m_beforeAllTestsInvoker->wasInvoked())
		{
			m_beforeAllTestsInvoker->invoke();
		}
    };

    void TestGroupHandle::invokeAfterAllTestsEvent() const {
		if (m_afterAllTestsInvoker && !m_afterAllTestsInvoker->wasInvoked())
		{
			m_afterAllTestsInvoker->invoke();
		}
    };

    void TestGroupHandle::invokeBeforeEachTestEvent() const {
		if (m_beforeEachTestInvoker)
		{
			m_beforeEachTestInvoker->invoke();
		}
    };

    void TestGroupHandle::invokeAfterEachTestEvent() const {
		if (m_afterEachTestInvoker)
		{
			m_afterEachTestInvoker->invoke();
		}
    };

	void TestGroupHandle::invokeBeforeAllGlobalEvent() const {
		if (m_beforeAllGlobalInvoker && !m_beforeAllGlobalInvoker->wasInvoked())
		{
			m_beforeAllGlobalInvoker->invoke();
		}
    };

    void TestGroupHandle::invokeAfterAllGlobalEvent() const {
		if (m_afterAllGlobalInvoker && !m_afterAllGlobalInvoker->wasInvoked())
		{
			m_afterAllGlobalInvoker->invoke();
		}
    };

    std::string const& TestGroupHandle::getGroupName() const {
        return m_group;
    }
} // end namespace Catch
