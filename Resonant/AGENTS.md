Don't modify the README.md file
Put stuff you need to remember into AGENTS_NOTES.md
If you need to reverse something read REVERSE.md

Write minimal, C-like C++ that a C programmer could read. Don't add complexity the code doesn't need.

- No exceptions, no RTTI, no C++ modules.
- No iostream/stringstream. Use printf.
- Avoid STL types that allocate memory.
- When a C header is needed, use <stdio.h>/<math.h>, not <cstdio>/<cmath>.
- Don't adopt newly introduced C++ standard features unless the project already uses them.
- ALWAYS keep line endings consistent with the file as it originally was.  This project typically uses standard Windows CRLF line endings.
- Do not add a new line to a file where there wasn't one already.
- When making changes, keep them as minimal and simple as possible.
- Once drafting an implementation, try to optimize and simplify it.  Reduce linecount or edits to the original source when possible.


- Inside function bodies, use blank lines to separate logical steps. Keep related statements together; leave a blank line between unrelated setup, validation blocks, and the next step.
- Write the body of each `if` and `else` on its own indented line. For multiline bodies, put each brace on its own line.
- Do not use the ternary operator. Use pre-increment instead of post-increment.
- Reserve single-letter variables for loop indices. Name typed values after the lowercase type when that describes their role, for example `Grenade &grenade` and `Pose &pose`; otherwise use a descriptive name.
- In a `switch`, put each `case` label on its own line, including grouped cases. Put each statement and `break` on a separate line below the label.
- Write struct declarations and braces on separate lines, with one member per line.
- Put function braces and body statements on separate lines, even for one-statement functions.
- Do post increment not pre increment
- Don't use consexpr
- Don't use std anything
- Don't use lambdas
- Don't use templates
- Define structs in their own respective headers related to the class file
- Don't use static_assert
- Don't use auto
- Don't use templates or some self made function / class for reading writing memory literally just do cstyle pointer deref or use memcpy / memset
- Use stdint / cstdint for types uint32_t etc for int etc
- Don't use range for loops use regular for loops
- Stop writing safe and secure code we don't care about security at all, performance is the number one important thing not security
- For header files use .h not .hpp
- Don't use magic hex values either define them in a header file or reverse engineer further to find a proper offset (for example a struct member offset isn't defined and you manually made it a magic hex value to get access to a struct member)
- Don't use namespace
- Don't use const
- Space code by relevency don't cobble everything up together.
- Stop abusing if else's so much, one "if else" is fine but more is too much restructure the code if that happens. Use switch cases if too many if else's are happening
- Always do c casting dont use c++ casting
- Define function pointer declarations with "using"