// alloc_count.h
//
// The test process's heap allocation counter. The replacement operator new/delete live in test_engine.cpp (one
// definition per program). Counting is off by default; a test turns it on around the loop it measures, so the rest of
// the suite runs as before. Single-threaded tests only.
#pragma once

extern bool g_testCountNew;    // count while true
extern long g_testNewCount;    // allocations counted so far
