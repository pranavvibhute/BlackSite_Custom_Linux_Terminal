# Contributing

Build with the debug and sanitized presets on Linux x86-64. Enable system GoogleTest with `-DBLACKSITE_GOOGLETEST=ON`. Keep dependencies local to their modules and report tests that require a kernel feature the test host lacks.

Add focused regression tests when changing grammar, process lifecycle or resource ownership. Include the actual command and result in the development log. Write a decision record when a change sets a durable architecture boundary.

Use focused commits with a descriptive subject, for example `feat: add the simple-command lexer` or `test: verify inherited command input`. Describe observable changes and verification in pull requests.
