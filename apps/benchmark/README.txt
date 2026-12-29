NGine Benchmark
===============

Measures the NGine engine: scenes, stress tests and a hosted game with the graphics card, a server
with simulated players and single CPU functions. The folder is complete: unpacking is enough, nothing is installed
and nothing is sent to the internet.

Requirements
------------

Windows 10 or 11 (64 bit) or Linux from Ubuntu 24.04. For scenes and stress tests a graphics card
with Vulkan 1.3 and a current driver; the benchmark uses mesh shaders and raytracing if they are
available. The server and the CPU functions need no graphics card.
The hosted game runs C# scripts if the .NET SDK 10 is installed; without it the report calls the
test "without-scripts".

Running
-------

In a terminal in this folder, on Windows with ".\ngine_benchmark.exe", on Linux with
"./ngine_benchmark":

  ngine_benchmark                          all scenes in 1080p High, takes a few minutes
  ngine_benchmark --list                   show presets, scenes, stress tests and servers
  ngine_benchmark --preset "1440p Ultra"   another preset
  ngine_benchmark --stress all             raise loads in stages instead of the scenes
  ngine_benchmark --server all             server with simulated players, without a graphics card
  ngine_benchmark --host all               hosting a game with simulated players
  ngine_benchmark --help                   all options
  ngine_bench                              single CPU functions

The report is printed to the terminal and saved as benchmark.json in the same folder; --out
<file.json> and --markdown <file.md> put it elsewhere and add a readable table. To compare two
reports:

  ngine_benchmark --compare before.json after.json

On Windows measure_reference.ps1 measures everything in a row and packs the reports into a ZIP file,
just under two hours without any input:

  powershell -ExecutionPolicy Bypass -File .\measure_reference.ps1

For comparable values: run on mains power, close other programs, and do not change the driver or the
settings of the graphics card between measurements.

Customizing
-----------

Presets, scenes and stress tests are text files under assets/benchmark/. New or changed files apply
at the next start.

The licenses of the libraries in use are in the folder licenses.
