# Bundled menu fonts

- **Lato Regular / Bold**, version 2.015 (2015-08-06), by Łukasz Dziedzic.
  Unmodified copies of the same files used in the approved Lato previews.
  Source: <https://www.latofonts.com/>.
  License: [SIL Open Font License 1.1](LICENSE-Lato.txt).

The pinned Dear ImGui font encoder compresses these into the executable during
the build. No system font package, runtime download or external font-file path
is required, including for installed or relocated executables. `cmake --install`
also installs the copyright/license notices under `share/licenses/lilt`.

The TTFs are not modified or subsetted. Their embedded metadata and original
licenses remain intact. No additional Python dependency is needed to build.
