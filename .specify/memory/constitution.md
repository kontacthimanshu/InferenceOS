<!--
Sync Impact Report
- Version change: 3.0.0 -> 3.0.1
- Amendment type: PATCH
- Rationale (3.0.1): Spec 006 (Target-OS Export and Import) creates explicit boundary surfaces.
  Principle VII now names user-initiated export media and import reports of outside names as
  permitted places for extensions, and keeps export dialogs, progress, and reports
  extension-hidden. The ordinary-view rule is unchanged in meaning.
- Modified principles (3.0.1): VII. Extension- and Provenance-Hidden User and Application Views
  (boundary-surface clarification).

Previous amendment (2.1.0 -> 3.0.0, MAJOR):
- Rationale: Feature 005 (Trusted-Creator File Typing and Provenance Companion) replaces the
  extension-hash companion with a kernel-written provenance companion. A user-typed extension was
  an unvetted label, and a hash of a <=3-byte extension gave no lookup benefit. The type now stays
  authoritative in the primary record, and provenance records who was allowed to declare it.
- Modified principles:
  - V. Authoritative Extension and Companion Hash -> V. Authoritative Extension and Provenance
    Companion (redefined; NON-NEGOTIABLE retained)
  - III. VFS-Mediated Storage Boundary (wording: hash companions -> companion records)
  - VI. Durable Save and Filesystem Integrity (hash mismatches -> tag/provenance mismatches;
    companion fence extended to promotion)
  - VII. Extension-Hidden User and Application Views -> VII. Extension- and Provenance-Hidden
    User and Application Views (hash-prefilter language removed; trust indicator permitted)
  - VIII. Application and Shell Mediation (trusted creators, routing-time trust, validators,
    CUI untrusted)
  - IX. Research-Gated Extension Registry (extension hash removed from registry)
  - XI. Freestanding C17 and Reproducible Builds (hash documentation -> provenance documentation)
- Added sections: None (Binding Technical Constraints gains a Trusted creators row).
- Removed sections: None.
- Migration impact: Incompatible on-disk change (InferenceOS-FS FormatVersion 2, companion record
  version 3). Volumes with FormatVersion 1 or companion version 1 or 2 are rejected at mount and
  must be reformatted; no migration is provided.
- Dependent artifacts needing follow-up (not changed by this amendment):
  - docs/inferenceos-fs.md, docs/limitations.md, README.md: hash-based lookup claims and companion
    layout (tracked by specs/005-trusted-creator-provenance FR-015, FR-028)
  - docs/validation/constitution-check.md: re-run against 3.0.0
  - specs/001-004: historical; their Constitution Checks reference 2.1.0
- Follow-up TODOs: None.
-->

# InferenceOS Constitution

## Core Principles

### I. Demonstrable Operating-System Scope

InferenceOS MUST be a bootable, open-source x86-64 operating-system demonstrator using UEFI and
QEMU as its primary reference environment. Its first usable release MUST provide a real kernel, a
standalone character user interface (CUI), a graphical user interface (GUI), persistent storage, a
shared Virtual Filesystem (VFS), and the versioned InferenceOS-FS filesystem.

The release MUST demonstrate file and directory creation, reading, writing, listing, renaming,
deletion, metadata inspection, flushing, and persistence across reboot. It MUST support an
InferenceOS-FS volume of at least 50,000,000,000 bytes.

InferenceOS MUST NOT be represented as production-ready, hardened, multi-user, network-complete,
or a general-purpose replacement for established operating systems unless those capabilities are
separately specified, implemented, and validated.

**Rationale**: The project is a focused operating-system and filesystem experiment. Release claims
must remain limited to demonstrated and tested behavior.

### II. Shared CUI and GUI Environments

The first usable release MUST provide both a standalone CUI and a graphical desktop. The CUI MUST
remain independently usable for recovery, diagnostics, and administration when the GUI is
unavailable or fails to initialize.

The CUI and GUI MUST be presentation layers over the same kernel services and mounted namespace.
Files changed through either interface MUST be visible through the other. The GUI MUST include a
terminal exposing the same command semantics as the standalone CUI and a graphical file browser
supporting navigation, folder creation, rename, deletion, and file inspection.

**Rationale**: Both interfaces must expose one coherent operating system rather than separate
storage implementations or namespaces.

### III. VFS-Mediated Storage Boundary

InferenceOS MUST contain a filesystem-independent VFS. Ordinary CUI commands, GUI components,
applications, and filesystem-independent kernel code MUST access persistent files through it.
InferenceOS-FS MUST implement the VFS contract and access storage through a generic block layer.

```text
CUI / GUI / applications
          |
          v
         VFS
          |
          v
   InferenceOS-FS
          |
          v
 Generic block layer
          |
          v
   Storage driver
```

The VFS MUST provide mount, unmount, create, open, close, read, write, seek, list, make-directory,
remove, rename, metadata-query, and flush operations. Ordinary callers MUST NOT manipulate raw
sectors, allocation tables, cluster chains, directory records, superblocks, or companion records.
Filesystem diagnostics MAY inspect them only through a validated privileged diagnostic interface.

**Rationale**: The VFS preserves one namespace and prevents presentation code from depending on
filesystem internals.

### IV. Versioned InferenceOS-FS Format

InferenceOS-FS MUST be a distinct, documented, versioned filesystem derived from selected FAT32
concepts. It MAY use FAT-style allocation tables, 32-bit entries, cluster chains, cluster-based
directories, allocation markers, redundant FAT copies, and an FSInfo-like hint. It MUST NOT be
advertised as standards-conforming FAT32.

The format MUST define its unique signature, version, byte order, sector and cluster geometry,
allocation layout, directory rules, capacity calculations, validation, and compatibility behavior.
All byte, sector, cluster, table, directory, file-offset, and capacity arithmetic MUST be
overflow-safe. A firmware-readable EFI System Partition MUST remain separate from the
InferenceOS-FS persistent volume.

**Rationale**: FAT-derived allocation keeps the demonstrator understandable while an explicit
format identity prevents false interoperability claims.

### V. Authoritative Extension and Provenance Companion (NON-NEGOTIABLE)

Every committed regular file MUST have two distinct 32-byte directory records: one primary
FAT32-derived record and one associated InferenceOS-FS provenance companion record.

The primary record MUST remain authoritative for filename, extension, attributes, first cluster,
file size, and primary metadata. File-type identity MUST be decided only by exact comparison of
the primary record's canonical extension bytes and length. The companion MUST NOT store a hash of
the extension.

The companion MUST contain a record-type identifier, version, commit flag, extension length,
provenance class, creator application identity and registry generation, unambiguous association
with its primary, a provenance integrity tag, record integrity information, and reserved space for
compatible evolution. Only the kernel MUST write provenance; no ordinary interface MAY supply or
alter it. Any cached trust value stored in the companion MUST be non-authoritative.

The format MUST define byte offsets, widths, byte order, encoding, provenance classes, tag
algorithm and input, association validation, integrity validation, and version behavior.
Build-time assertions MUST validate fixed sizes and offsets.

The provenance tag is integrity metadata. It MUST NOT be treated as a filename, proof of content
type, unique identifier, or security credential against raw-disk or diagnostic access, unless a
later approved specification defines a keyed tag and its exact threat scope. Documentation MUST
state what tampering the tag does and does not detect.

**Rationale**: The type says what a file is; provenance says who was allowed to declare it. Both
are OS-owned, and exact extension comparison preserves correctness.

### VI. Durable Save and Filesystem Integrity (NON-NEGOTIABLE)

A regular-file save MUST persist acknowledged content and allocation state, persist the primary
record, then persist or update its companion before reporting the file as fully committed. An
uncommitted companion MUST act as the visibility fence for create, save, rename, delete, and
provenance promotion. A companion failure MUST prevent exposure as a healthy committed file. A
rename, copy, or promotion MUST recompute association, provenance, and tag before commit is
reported.

Flushed content, allocation state, primary metadata, and companion metadata MUST survive reboot.
The filesystem MUST detect missing, orphaned, duplicate, ambiguous, malformed, or unsupported
companions; integrity failures; provenance-tag or association mismatches; invalid provenance
classes; malformed allocation data; cluster loops;
out-of-range clusters; invalid reserved-cluster use; inconsistent sizes; arithmetic overflow; and
unsupported versions. Unsafe corruption MUST NOT be silently mounted writable.

The persistent volume MUST address at least 50,000,000,000 bytes. A sparse 64 GiB or larger
reference disk MAY be used. Formatting, mounting, accounting, directory growth, allocation, and I/O
MUST operate at or above the minimum capacity.

**Rationale**: File data and defining companion metadata form one durability contract.

### VII. Extension- and Provenance-Hidden User and Application Views

Ordinary File Explorer views, ordinary CUI listings, and application-facing enumeration MUST NOT
reveal raw extensions, provenance classes, creator identities, generations, or tags. They MUST
present extension-hidden names and MAY present icons selected by the operating system from
authoritative metadata. They MAY present a coarse trust indicator with exactly three values
(verified, unverified, untyped) computed at listing time.

Explicit kernel-owned CUI or GUI diagnostics MAY reveal extension, provenance class, creator
identity and generation, current trust evaluation, tag algorithm and validity, companion version,
validation status, and primary association. Companions MUST never appear as separate user files.
Search and type selection MUST compare authoritative extensions exactly and MUST NOT merge, hide,
replace, or misclassify files.

Two boundary surfaces lie outside ordinary views and MAY carry extensions: (a) media written by an
explicit, user-initiated export, where names regain their authoritative extensions; and (b) import
reports that show the names of outside files not yet imported. Export disks MUST NOT be mounted
into the ordinary namespace. Export dialogs, progress, and reports MUST still hide extensions.
Provenance MUST never be written to export media.

**Rationale**: Normal presentation hides implementation metadata and gives users only a safe trust
signal, while explicit diagnostics keep the filesystem experiment observable.

### VIII. Application and Shell Mediation

For the demonstrator, File Explorer and applications MUST request file enumeration and operations
through operating-system services exposed by the shell-facing system-call layer. That layer MUST
mediate kernel/VFS services; it MUST NOT implement an alternate filesystem path or expose raw
directory records.

File Explorer MUST receive display-safe entries and type/icon identifiers without extensions or
provenance. A proprietary application MUST receive only files matching types registered for that
application, represented by opaque handles and permitted metadata.

The kernel MUST maintain a Trusted Application Registry that only the OS controls. It holds each
application's OS-assigned identity, generation, trust state, and declarable types. Only an
application trusted at commit time MAY declare a type as trusted-declared, and only for types in
its declarable list. Every other caller, including the CUI, is an untrusted creator whose typed
files are unverified. Trust MUST be evaluated at routing time from stored provenance and the
current registry, so revocation takes effect without rewriting files. A missing or corrupt
registry MUST fail closed.

Routing a file to a type handler MUST require an exact authoritative type match, a satisfied
provenance policy, and a passing content validator where one exists for the type. Opening a file
MUST NOT change its provenance; promotion MUST be an explicit action. Binary-mode access MAY serve
any healthy file without revealing its type or provenance.

Custom applications MUST NOT query hidden extensions or provenance, claim arbitrary hidden types,
or bypass operating-system type selection. For a proprietary format, custom applications MUST use the
proprietary application's documented official API or another approved interoperability contract.
InferenceOS MUST verify authoritative extension identity internally before returning content.

A future production system MAY replace shell mediation with a formal native API only through an
approved specification preserving the VFS, metadata-hiding, authorization, provenance, and
type-safety guarantees.

**Rationale**: Central mediation lets applications trust OS type selection without learning or
manipulating hidden metadata, and ensures that an unvetted label is never mistaken for a vetted
type.

### IX. Research-Gated Extension Registry

InferenceOS-FS MAY contain an optional Extension Registry Block. When enabled, it MUST contain at
most one logical entry per canonical extension. Saving another file with the same extension MUST
refresh that entry rather than create a duplicate type entry. Registry records MUST NOT store an
extension hash.

The registry MAY optimize type enumeration and search, but MUST NOT be authoritative for identity,
extension equality, health, or correctness. Correct behavior MUST continue when it is disabled,
missing, stale, corrupt, or full. It MUST be rebuildable from authoritative file metadata.

Claims of saved branches, cycles, or time are hypotheses. Default enablement requires reproducible
comparison of instructions, branches, cycles, and user-visible latency against a disabled baseline.
Without demonstrated benefit and unchanged correctness, it MUST remain disabled by default.

**Rationale**: Experimental optimization must be measurable and unable to weaken correctness.

### X. Layered GUI and Shared Input

The GUI MUST follow this dependency direction:

```text
Applications / desktop shell
            |
 Widgets / terminal / file browser
            |
 Window manager or compositor
            |
 2D graphics and text rendering
            |
 Framebuffer / graphics abstraction
            |
 Supported QEMU graphics device
```

Keyboard and pointer drivers MUST feed a shared input-event abstraction consumed by CUI and GUI.
The GUI MUST provide pixel-addressable output, basic drawing, raster text, pointer rendering,
keyboard and pointer events, minimal window management, a terminal, a file browser, and a desktop.

Specifications and plans MUST define the graphics abstraction, pixel model, primitives, font,
input events, pointer semantics, window ownership and z-order, repaint behavior, desktop duties,
terminal integration, File Explorer VFS integration, and recovery. InferenceOS-FS MUST NOT depend
on GUI state or graphical types.

**Rationale**: Layering adds graphics without coupling storage to presentation state.

### XI. Freestanding C17 and Reproducible Builds

All project-owned source MUST reside beneath `src`. Kernel, VFS, filesystem, block, input, CUI,
GUI, rendering, windowing, command, and support code MUST use freestanding ISO C17 except for
narrowly approved GCC/Clang extensions and minimum required x86-64 assembly.

GCC and Clang MUST both be supported. Extensions MUST be source-controlled and SHOULD be isolated
behind portability abstractions. Assembly MUST be limited to CPU mechanisms not reasonably
expressible through approved C interfaces. Filesystem policy, allocation, hashing, parsing,
filename handling, GUI layout, rendering, windowing, and command semantics MUST NOT use assembly.

A clean checkout MUST produce a bootable QEMU image through one documented workflow. The project
MUST publish source, build scripts, filesystem and provenance documentation, CUI/GUI documentation,
tests, a launch configuration, known limitations, and an approved open-source license.

**Rationale**: Freestanding C17, controlled extensions, and dual-compiler support keep low-level
behavior explicit and reproducible.

## Binding Technical Constraints

| Area | Binding requirement |
|---|---|
| Architecture / firmware | x86-64 / UEFI |
| Primary environment | QEMU |
| Kernel | Minimal modular monolithic |
| Source / language | `src` / freestanding ISO C17 |
| Compilers / assembly | GCC and Clang / minimal isolated x86-64 |
| Interfaces / recovery | Mandatory CUI and GUI; CUI usable without GUI |
| Storage boundary | One VFS namespace; InferenceOS-FS behind VFS and block layer |
| Allocation | FAT32-derived FAT and cluster model |
| Directory records | Distinct 32-byte primary and 32-byte provenance companion records |
| Type authority | Exact extension comparison; no extension hash |
| Trusted creators | Kernel-controlled Trusted Application Registry; trust evaluated at routing time; CUI untrusted |
| Ordinary presentation | Extensions and provenance hidden; type icons and three-value trust indicator permitted |
| Application access | Shell-mediated demonstrator calls; OS selection by type, provenance, and content validation |
| Extension registry | Optional, non-authoritative, benchmark-gated |
| Persistent volume | At least 50,000,000,000 bytes; sparse image permitted |
| Graphics / input | Layered pixel graphics; shared keyboard and pointer events |
| Deferred by default | Networking, multi-user security, POSIX compatibility, dynamic linking, package management, journaling, snapshots, encryption, compression, automatic repair, and FAT32 interoperability for the InferenceOS-FS root volume |

## Development Workflow and Quality Gates

Every specification and plan MUST include a Constitution Check proving, where applicable:

- mandatory CUI, GUI, and independent CUI recovery remain intact;
- all ordinary access shares one VFS namespace and InferenceOS-FS stays behind it;
- primary and companion records remain distinct, and type identity uses exact extension comparison;
- only the kernel writes provenance, and trust is evaluated at routing time;
- ordinary views and applications do not receive extensions or provenance;
- shell and application mediation cannot bypass the VFS;
- save ordering preserves file health;
- the registry remains optional, non-authoritative, and benchmark-gated;
- minimum filesystem capacity remains supported;
- GUI/input dependency directions remain intact;
- freestanding C17, extension allowlisting, dual compilers, and minimal assembly remain enforced;
  and
- release claims remain limited to tested capabilities.

Before an on-disk change is implemented, its specification MUST define offsets, widths, byte
order, version/capacity implications, create/save/rename/delete/interruption/recovery behavior, and
tests. Before a foundational GUI contract is implemented, its specification MUST define every
graphics, input, windowing, desktop, terminal, browser, and recovery boundary listed in Principle X.

Validation MUST cover CUI boot; GUI startup and failure recovery; keyboard and pointer input;
drawing and windowing; terminal and browser; cross-interface namespace coherence; format/mount and
minimum-capacity geometry; file lifecycle; companion and provenance-tag validation;
extension-changing rename; trusted, untrusted, revoked, and unknown creators; validator routing
and explicit promotion; rejection of older format versions; malformed metadata/allocation; reboot persistence; write/flush failures;
application metadata boundaries; registry-disabled correctness and enabled benchmarks; and GCC and
Clang builds.

Specifications MUST define user value, testable behavior, scope, assumptions, edge cases,
measurable outcomes, and a Constitution Check. Plans MUST resolve unknowns, record decisions and
alternatives, define concrete source structure and contracts, and re-check the constitution after
design. Tasks MUST be dependency ordered, independently verifiable, mapped to requirements or user
stories, and include required validation.

## Governance

This constitution is the highest governing artifact for InferenceOS. Specifications, plans, tasks,
implementation, tests, and release documentation MUST comply. When another artifact conflicts,
this constitution controls until an amendment is approved.

An amendment MUST document its rationale, affected principles, migration impact, and dependent
artifact changes. Compliance MUST be reviewed for specifications, plans, tasks, and every change
affecting governed kernel, storage, metadata, application, CUI, GUI, compiler, or assembly behavior.

Versions follow semantic versioning:

- **MAJOR**: incompatible removal or redefinition of a core principle or purpose;
- **MINOR**: new principle or materially expanded compatible governance; and
- **PATCH**: non-semantic clarification or correction.

Implementation choices not bound here—including exact signatures, geometry, algorithms, device
models, pixel formats, fonts, events, compositor policy, controller, and reference-disk size—MUST
be selected in approved specifications and plans.

**Version**: 3.0.1 | **Ratified**: 2026-08-08 | **Last Amended**: 2026-12-18
