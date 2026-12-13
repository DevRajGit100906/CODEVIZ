# Change Log

All notable changes to the CP Iterator extension are documented in this file.

## [0.1.0]

- **Visualize** a single-file C++ program step by step: call stack with locals and return values, globals, heap objects laid out as lists and trees, pointer arrows to heap objects, stack variables and array cells, STL containers, changed values highlighted.
- Editor arrows for the next line to execute and the line that just executed, as in CodeChef's visualizer; step from the editor with Ctrl+Alt+← / →.
- Program input per file, with the part already read crossed out; program output up to each step.
- Crash banners (null pointer, out of bounds, stack overflow, division by zero) with **Jump to crash**; limit banners for the step, time and output limits.
- Compile errors and warnings as squiggles.
- **Analyze Complexity**: line counts from gcov on growing random inputs, best-fit growth rate, chart, hottest lines, and a time-limit estimate.
- Records with **cvdb**, a debugger written for this project; the extension finds it bundled, in the workspace or on PATH.
