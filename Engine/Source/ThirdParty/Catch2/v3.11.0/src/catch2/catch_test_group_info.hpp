
//              Copyright Catch2 Authors
// Distributed under the Boost Software License, Version 1.0.
//   (See accompanying file LICENSE_1_0.txt or copy at
//        https://www.boost.org/LICENSE_1_0.txt)

// SPDX-License-Identifier: BSL-1.0
#ifndef CATCH_TEST_GROUP_INFO_HPP_INCLUDED
#define CATCH_TEST_GROUP_INFO_HPP_INCLUDED

#include <catch2/interfaces/catch_interfaces_group.hpp>
#include <catch2/internal/catch_constants.hpp>

#include <string>

namespace Catch {

    class TestGroupHandle {
        std::string m_group = DefaultGroup;
		mutable IGroupLifecycleEventInvoker* m_beforeAllTestsInvoker = nullptr;
		mutable IGroupLifecycleEventInvoker* m_afterAllTestsInvoker = nullptr;
		mutable IGroupLifecycleEventInvoker* m_beforeEachTestInvoker = nullptr;
		mutable IGroupLifecycleEventInvoker* m_afterEachTestInvoker = nullptr;
		mutable IGroupLifecycleEventInvoker* m_beforeAllGlobalInvoker = nullptr;
		mutable IGroupLifecycleEventInvoker* m_afterAllGlobalInvoker = nullptr;
    public:
        TestGroupHandle( std::string group ):
            m_group( group ) {}

		TestGroupHandle() {}

        void setBeforeAllTestsInvoker(IGroupLifecycleEventInvoker* beforeAllTestsInvoker) const;
        void setAfterAllTestsInvoker(IGroupLifecycleEventInvoker* afterAllTestsInvoker) const;
        void setBeforeEachTestInvoker(IGroupLifecycleEventInvoker* beforeEachTestInvoker) const;
        void setAfterEachTestInvoker(IGroupLifecycleEventInvoker* afterEachTestInvoker) const;
		void setBeforeAllGlobalInvoker(IGroupLifecycleEventInvoker* beforeAllGlobalInvoker) const;
        void setAfterAllGlobalInvoker(IGroupLifecycleEventInvoker* afterAllGlobalInvoker) const;

        void invokeBeforeAllTestsEvent() const;
        void invokeAfterAllTestsEvent() const;
        void invokeBeforeEachTestEvent() const;
        void invokeAfterEachTestEvent() const;
		void invokeBeforeAllGlobalEvent() const;
        void invokeAfterAllGlobalEvent() const;

        std::string const& getGroupName() const;
    };

}

#endif // CATCH_TEST_GROUP_INFO_HPP_INCLUDED
