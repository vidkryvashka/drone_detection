---
name: code-explore
description: Explores code for bugs, style issues, and best practices. Use when reviewing pull requests or checking code quality.
---

# Code Review Skill

When reviewing code, follow these steps:

## Review checklist

- **Style**: Follow project naming and architectural patterns.
- **Performance**: Identify potential bottlenecks or inefficiencies.
- **Token efficiency**: Do not open, do not read
	files mentioned in .gitignore , include/foreing/* , src/vision/fast9.c files
	because they are unneccesary and sometimes too big. Function declarations are enough.
- **Inter-session emory**: Try use existing AI cache files or create them.
