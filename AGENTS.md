# Repository guidelines

## Testing policy

These rules govern new and revised tests. Existing tests are not examples of
acceptable practice merely because they already exist.

### Test program behavior

- Test what Lilt does: input handling, core interoperability, audio/video
  correctness, persistence, error handling, recovery, and user interactions.
- Do not test assets, Markdown files, documentation, or the tests themselves.
  Do not scan source files to enforce ordinary source spelling or structure.
- Running the program with its normal assets is allowed. Assert the resulting
  program behavior, not asset contents, provenance, hashes, inventory, or chosen
  artwork.

### Test guarantees, not implementations

- A test should continue to pass after an implementation is replaced by another
  implementation with the same externally observable behavior.
- Unit tests may call internal helpers and inspect state when doing so verifies
  a behavioral guarantee. Internal access does not justify fixing algorithms,
  object layouts, allocation strategies, private resource identities, or call
  sequences in place.
- Test doubles and fault injection are allowed, including deterministic audio
  device failures and fixture Libretro cores. Assert the resulting failure,
  preservation, cleanup, or recovery behavior, not incidental mechanics.
- For regressions, reproduce the problematic situation and verify the required
  outcome. Prefer a test that fails before the fix and passes afterward without
  knowing how the fix was implemented.
- Exact values and counts are appropriate when they express a behavioral
  contract, such as preserved save bytes or correctly routed player input.
  They are not appropriate merely because the current implementation uses them.

### Keep wording and subjective presentation flexible

- Do not assert exact human-facing strings: labels, notifications, descriptions,
  help text, or diagnostic prose. If it could be translated without changing
  behavior, its wording must not be fixed by a test.
- Exact non-translatable interface values are allowed: Libretro option keys and
  values, stable machine identifiers, command-line flags, JSON field names,
  format signatures, and numeric error codes.
- Identify UI controls by stable machine identifiers rather than translated
  labels. Check error presence, severity, and effects rather than message text.
- Do not test subjective choices such as menu icon selection, palette choices,
  decorative styling, or the exact number of snowflakes.
- Objective UI and rendering checks are allowed: controls remain usable,
  content fits the viewport, text is not clipped, pointer coordinates map
  correctly, and images are not corrupted. Synthetic pixel patterns may verify
  pixel formats, orientation, scaling, and frame boundaries.
- Do not use exact screenshots or decorative pixel values to freeze appearance.

### Write tests in C++

- Test cases, fixtures, assertions, and behavioral test orchestration must be
  written in C++.
- CMake/CTest registration and external environment tools such as `xvfb-run` may
  build or launch C++ tests. Do not move assertions into shell, Python, or CMake
  scripts as a workaround.

### Keep execution isolated

- Use private temporary directories and synthetic test data. Do not modify
  real settings, saves, firmware, or game libraries.
- Isolate display, audio, and controller input where needed. Automated tests
  must not consume input from or send effects to the user's physical controllers.
- Make failure injection repeatable and restore resources and environment
  changes afterward. Avoid timing assumptions that merely reflect one machine.
