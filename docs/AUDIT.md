# Phase 7 maintenance review

Baseline 697e424fd9c19c901f1f5c2de1719979cc525dc8. The review combined
source inspection of data flows, compiler analysis of all 26 C translation
units, loopback regressions and instrumented runs. Severity reflects possible
impact. These eight grouped observations include two test issues. None was
classified Critical or High. This is a first-party review with incomplete
path coverage.

| ID | Module | Severity | Cause | Status and change | Regression evidence | Remaining limitation |
|---|---|---|---|---|---|---|
| P7-01 | URL, render, config | Medium | Entry points handled embedded user information inconsistently | Fixed by normalizing web targets and rejecting credential-bearing defaults | test_browsing boundary_checks and test_display_limits_and_transport | Shell history and query secrets are outside this filter |
| P7-02 | HTTP, TUI | Medium | Redirect policy allowed a transport downgrade and the form session flag ignored the action origin | Fixed by rejecting downgrade redirects and omitting the cross-origin jar | test_display_limits_and_transport, test_redirect_methods_and_cross_origin_post, cookie scope suite | Direct non-password HTTP actions remain possible. Cross-origin form cookie isolation has indirect coverage |
| P7-03 | Input, display, downloads | Medium | Directional formatting could change the visual order of labels | Fixed by shared filtering and rejection in names and URLs | boundary_checks and test_display_limits_and_transport | Similar glyphs and terminal width differences remain |
| P7-04 | HTTP | Low | Skipped bodies lacked a cumulative byte budget and long metadata could be ignored or shortened | Fixed by checking discarded bytes and rejecting overlong type and disposition | test_display_limits_and_transport | Streaming downloads have a separate cap |
| P7-05 | HTML, forms, page, layout | Low | Traversal and allocation accounting did not consistently constrain node count, vector capacity and edit growth | Fixed by post-parse checks, guarded accounting and disabling incomplete forms | test_display_limits_and_transport and C layout/cache tests | DOM construction occurs before traversal checks |
| P7-06 | Downloads | Low | Cookie state alone determined retry eligibility, retaining potentially sensitive query URLs | Fixed by excluding queries and fragments from retry | test_download_retry_avoids_queries compares cancellation with and without a query | Path tokens remain possible |
| P7-07 | Profile PTY fixture | Informational | Pending URL appeared before the document committed under concurrent test load | Fixed by waiting for the body before bookmarking | test_bookmarks_search_edit_duplicate_open_delete | Timing depends on PTY scheduling |
| P7-08 | PTY session | Informational | Exit polling could precede the final read from a short-lived process | Fixed by consuming queued bytes on exit before applying the original predicate | test_dump_override_with_tty and a locally forced select timeout before exit polling | The forced schedule establishes a possible cause of the observed blank screen |

## Ownership and evidence limits

Navigation owns pending transfers, page state and the optional response
snapshot. A tab can transfer a suspended form page to inactive storage.
Page teardown releases the rendered document and form model. Submission
buffers belong to the editor until handed to the request via a copy.
Cancellation and completion release the request and close temporary files.
Tests cover normal transitions, failed loads, interruption and private exit.
The review also tightened missing-entry checks, sensitive title handling
and prompt visibility. Fault injection at every allocation, power loss,
independent source audit and coverage-guided testing remain open.

The initial GCC diagnostics included time conversions, shadowing and
possible null or ownership paths. Explicit casts, local naming, lifecycle
guards and clearer ownership resolved the diagnostics. They are not counted
as independently confirmed security defects. See [Testing](TESTING.md)
and [Benchmarks](BENCHMARKS.md) for the scope of the measurements.
