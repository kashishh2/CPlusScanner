# External rule pack format

CPlusScanner does not bundle CIS recommendation text or CIS-derived rules. Rule packs are local UTF-8 TSV files supplied by the operator. Keep benchmark content and derived rule packs in a location whose terms allow their use. Do not add restricted rule packs to this repository.

Each line is tab separated. Empty lines and lines starting with `#` are ignored. A pack is limited to 1 MiB, 1000 rules, and 4096 bytes per line.

~~~text
CPLUSSCANNER_RULEPACK<TAB>1
benchmark<TAB>Local benchmark or policy name
version<TAB>source version
target<TAB>ubuntu<TAB>22.04
rule<TAB>ID<TAB>Title<TAB>Profile<TAB>Collector<TAB>Argument<TAB>SecondaryArgument<TAB>Operation<TAB>Expected<TAB>automated|manual
~~~

The profile must be one of `Level 1 - Server`, `Level 2 - Server`, `Level 1 - Workstation`, or `Level 2 - Workstation`. The target OS and version must match the connected target exactly; otherwise the scan is marked not evaluated.

## Supported collectors

All automated collectors are read-only and return bounded scalar evidence. Rule packs cannot specify shell commands.

| Collector | Argument | Secondary argument | Returned value |
|---|---|---|---|
| `file_exists` | Absolute path | Empty | `present` or `absent` |
| `file_mode` | Absolute path | Empty | Numeric permission bits in octal |
| `sysctl_value` | Kernel key such as `kernel.randomize_va_space` | Empty | Current value |
| `dpkg_package` | Debian package name | Empty | `installed` or `not-installed` |
| `mount_option` | Absolute mount point | Mount option such as `nodev` | `present` or `absent` |

Operation is `equals` or `not_equals`. Manual entries use `manual` as the final field and do not invoke a collector. Unsupported evidence must be represented as an Error or Not evaluated result, never as Pass.

See [`examples/demo-rule-pack.tsv`](examples/demo-rule-pack.tsv) for a harmless local test pack. It is not a CIS benchmark and is not suitable for security assessment.
