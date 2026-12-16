// Copyright 2026 Alex313031. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef WINWRAP_TEST_WINWRAP_CRT_TESTS_H_
#define WINWRAP_TEST_WINWRAP_CRT_TESTS_H_

// Runs the tests of winwrap's msvcrt.dll functions, and reports through
// CHECK like every other test. Does nothing in a build where winwrap has no
// such functions, so wmain calls it without asking.
void RunCrtTests();

#endif // WINWRAP_TEST_WINWRAP_CRT_TESTS_H_
