# Feature Specification: Target-OS Export and Import

**Feature Branch**: `006-target-os-export`

**Created**: 2026-12-18

**Status**: Draft (clarified 2026-12-18)

**Input**: User description: "When a user copies files out of InferenceOS, they choose the operating system on which the copied files will be opened: Windows, macOS, or Linux (any variant). InferenceOS then writes the files in a filesystem and naming form that the chosen target OS understands. Exported names regain their authoritative extension; provenance never leaves InferenceOS; per-target naming conflicts are resolved deterministically and reported; import goes through the spec-005 import service. Builds on specs/005-trusted-creator-provenance FR-029 to FR-031."

## Background and Motivation

Email, archives, USB sticks, and network shares all carry a file's type in its filename. Inside
InferenceOS the type is hidden and OS-owned, so every crossing of the volume boundary has to say
exactly how the extension is put back on the way out and taken off on the way in. Without a rule,
type information leaks into ordinary views or is lost.

The user chooses the operating system that will open the copied files. In practice the three
targets share one filesystem that all of them read and write natively with no extra software: FAT32
with short (8.3) names. InferenceOS names are already 8.3, so no long-filename algorithm is needed.
The target choice therefore mostly selects **naming and housekeeping rules**, not different on-disk
formats. Writing NTFS or APFS would need proprietary or reverse-engineered implementations, which
the constitution forbids.

| Target | Reads/writes FAT32 natively | Profile-specific rules |
|---|---|---|
| Windows | Yes | Reserved device names; forbidden characters; extension decides the default application |
| macOS | Yes | Adds `._*` and `.DS_Store` housekeeping files to foreign volumes; extension decides the default application |
| Linux (any variant) | Yes (kernel FAT driver) | Case-sensitive tools; extension or content sniffing decides the default application |
| Portable | — | Union of all rules above, so the media opens cleanly on any of the three |

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Export Files for a Chosen OS (Priority: P1)

As a user, I select files or folders in File Explorer (or name them in the CUI), choose
"Windows", "macOS", "Linux", or "Portable", and choose an export disk. InferenceOS writes the
files there with names that the target OS understands, so that double-clicking each file on the
target opens it in the right application.

**Why this priority**: This is the feature. Without it, files cannot leave InferenceOS in a usable
form.

**Independent Test**: Export `REPORT` (type `TXT`), `PHOTO` (type `JPG`), and `NOTES` (untyped)
with each profile to a blank export disk. Attach the disk to a real or virtual Windows, macOS, and
Linux machine and confirm the names and that each typed file opens in the default application for
its extension.

**Acceptance Scenarios**:

1. **Given** a file displayed as `REPORT` with authoritative type `TXT`, **When** it is exported with any profile, **Then** the export disk contains `REPORT.TXT` with byte-identical content.
2. **Given** an untyped file `NOTES`, **When** it is exported, **Then** the export disk contains `NOTES` with no extension.
3. **Given** a folder `/DOCS` containing files and subfolders, **When** it is exported, **Then** the same folder structure is created on the export disk, up to the depth and path limits of FR-012.
4. **Given** the export dialog or CUI command, **When** the user chooses files and a profile, **Then** no extension, provenance, or tag is displayed before or during export (FR-021).
5. **Given** an export finishes, **When** the report is shown, **Then** it lists the counts of files exported, renamed, skipped, and failed, with the display name and reason for each one not exported as-is.

---

### User Story 2 - Target-Specific Naming Conflicts Are Reported, Never Hidden (Priority: P1)

As a user exporting for Windows or Portable, if a file's name is not valid on the target (for
example `CON` or `AUX`), InferenceOS renames it by a fixed rule and tells me, rather than writing a
file the target cannot open or silently dropping it.

**Why this priority**: Silent renames or drops on export are where users lose files and where
extension-hiding designs leak.

**Independent Test**: Export files named `CON`, `AUX`, `COM1`, and `LPT9` (each typed `TXT`) with
the Windows, Portable, macOS, and Linux profiles and compare results to FR-008 to FR-010.

**Acceptance Scenarios**:

1. **Given** a file `CON` of type `TXT`, **When** it is exported with the Windows or Portable profile, **Then** it is written as `CON_.TXT` and listed as renamed in the report.
2. **Given** the same file, **When** it is exported with the macOS or Linux profile, **Then** it is written as `CON.TXT` unchanged.
3. **Given** a renamed result would clash with a file already being exported to the same folder, **When** export runs, **Then** the next deterministic candidate is used (FR-009) and both files are reported.
4. **Given** a name already exists on the export disk, **When** export runs, **Then** behavior follows the user's overwrite choice (FR-011) and is reported either way.

---

### User Story 3 - Import Files Back Safely (Priority: P2)

As a user, I attach a disk written by Windows, macOS, Linux, or InferenceOS and import its files
into a folder. The extension becomes the hidden authoritative type, files are marked
external/unverified, and OS housekeeping files are skipped and reported.

**Why this priority**: Moving files in is the other half of the boundary, and it reuses the
spec-005 import service.

**Independent Test**: Prepare a FAT32 disk on each OS containing `REPORT.TXT`, `NOEXT`, `A.B.C`,
`.DS_Store`, `._REPORT.TXT`, and a long-named file such as `My Report.docx`. Import it and compare
the results with FR-014 to FR-019.

**Acceptance Scenarios**:

1. **Given** `REPORT.TXT` on the import disk, **When** it is imported, **Then** it appears as `REPORT` with type `TXT`, class external-import, and identical bytes.
2. **Given** `NOEXT`, **When** it is imported, **Then** it appears untyped.
3. **Given** `.DS_Store`, `._REPORT.TXT`, `Thumbs.db`, `desktop.ini`, `System Volume Information`, `$RECYCLE.BIN`, `.Trashes`, `.Spotlight-V100`, or `.fseventsd`, **When** the disk is imported, **Then** each is skipped and listed as "OS housekeeping".
4. **Given** a file that has a long name (for example `My Report.docx`), **When** it is imported, **Then** it is skipped and listed as "long name not supported" by its short alias (FR-017).
5. **Given** a name that would collide with an existing display name in the destination folder, **When** it is imported, **Then** it is reported as "already exists" and not imported, consistent with the feature-004 uniqueness rule.

---

### User Story 4 - Round Trip Preserves Name, Type, and Content (Priority: P2)

As a user, I can export files, open or edit them elsewhere, and import them back without losing
their base name, type, or content. Only their provenance is reset to external/unverified, because
InferenceOS cannot know what happened to them outside.

**Why this priority**: This proves that the boundary rule is lossless in both directions.

**Independent Test**: Export a folder of typed and untyped files with the Portable profile, import
it into an empty folder, and compare base names, types (via diagnostics), and bytes.

**Acceptance Scenarios**:

1. **Given** 50 files of mixed types, **When** they are exported and imported back without changes, **Then** all 50 have the same base name, type, and bytes, and class external-import.
2. **Given** a file was renamed to `X.Y.Z` on the other OS, **When** it is imported, **Then** it is rejected as "name not representable" (spec 005 FR-030).

---

### User Story 5 - Prepare an Export Disk (Priority: P3)

As a user, I can prepare a blank disk as an export disk that all three target OSes can read and
write, or use a FAT32 disk that another OS already prepared.

**Why this priority**: Needed for a first export, but a disk prepared on another OS also works.

**Independent Test**: Prepare a blank virtual disk from InferenceOS, then attach it to Windows,
macOS, and Linux and confirm each mounts it read-write without repair prompts.

**Acceptance Scenarios**:

1. **Given** a blank, unmounted, non-root disk, **When** the user prepares it as an export disk, **Then** it is formatted as FAT32 with short names only and reported as an export disk.
2. **Given** the disk holding the mounted InferenceOS-FS root, **When** the user tries to prepare or export to it, **Then** the request is refused.
3. **Given** a disk with an InferenceOS-FS volume, **When** the user tries to prepare it as an export disk, **Then** InferenceOS asks for explicit confirmation because formatting destroys the volume.

---

### Edge Cases

- Export disk removed or failing mid-export: the operation stops. Every file written before the failure is complete and listed. The partial file being written is deleted or listed as failed. The report never claims success for unflushed data.
- Export disk full: the files that fit are completed. The rest are listed as "no space", and no file is truncated.
- A file of 4 GiB or more cannot occur, because InferenceOS-FS already limits files to `0xFFFFFFFF` bytes, which equals the FAT32 limit.
- Exported files get the export time as their modified time when the clock is available, otherwise 1980-01-01 00:00 (the FAT32 minimum). Times are not round-tripped into InferenceOS-FS, which stores none.
- A file that is unverified under spec 005 is exported only after the user confirms (FR-007). If the user declines, it is skipped and reported; in a non-interactive CUI export it is skipped.
- A mixed-case name such as `Report.txt` saved on Windows has a long-filename entry and is skipped on import (FR-017), even though it looks short.
- An InferenceOS-FS volume is attached as an import source: it is refused, because InferenceOS-to-InferenceOS transfer is out of scope.
- A FAT32 disk with corrupt structures: import is refused for unsafe structures, and files from damaged directories are reported, never guessed.
- An export disk is attached while the ordinary namespace is in use: it never appears in `dir` or File Explorer as a browsable volume (FR-020).

## Clarifications

### Session 2026-12-18

- Q: Which destination formats are in scope? → A: A FAT32 export disk with short names only. No archives and no other filesystems (FR-003).
- Q: How are unverified files exported? → A: Only after the user confirms once per export; otherwise they are skipped and reported (FR-007).
- Q: How are long-named files imported? → A: Skipped and reported. Long-filename entries are detected by attribute only and never decoded (FR-017).

## Requirements *(mandatory)*

### Functional Requirements

#### Export

- **FR-001**: The OS MUST provide an export action in File Explorer and the CUI. It takes one or more display paths (files or folders), a target profile (Windows, macOS, Linux, or Portable), an export disk, and an overwrite choice.
- **FR-002**: Export MUST read source files through the VFS and MUST write to a separate export disk that is never the disk holding the mounted InferenceOS-FS root.
- **FR-003**: The only destination format MUST be a FAT32 export disk with short names only, for every profile. Archive files (such as ZIP) and other filesystems (such as ext4, NTFS, or APFS) are out of scope.
- **FR-004**: An exported name MUST be the file's base name, then `.` and the authoritative extension for typed files, or the base name alone for untyped files. Base and extension MUST be the stored canonical uppercase bytes.
- **FR-005**: File content MUST be copied byte-for-byte. No line-ending, encoding, or other content conversion is performed.
- **FR-006**: Provenance class, creator identity, generation, tag, TrustHint, companion records, and the Extension Registry MUST NOT be written to the export disk in any form.
- **FR-007**: Before writing, export MUST count the selected files whose spec-005 effective status is unverified. If the count is above zero, the user MUST confirm once per export that those files may carry their declared type on the target. The prompt shows the count and the display names, never the types. If the user confirms, the files are exported with their extension and marked "unverified" in the report. If the user declines, they are skipped and reported as "unverified, not exported". Verified and untyped files need no confirmation. A CUI export that is not interactive MUST treat a missing confirmation as declined.

#### Target naming rules

- **FR-008**: The Windows and Portable profiles MUST treat these base names as reserved, case-insensitively and regardless of extension: `CON`, `PRN`, `AUX`, `NUL`, `COM1`–`COM9`, `LPT1`–`LPT9`. The macOS and Linux profiles MUST NOT apply this rule.
- **FR-009**: A reserved or clashing base name MUST be renamed by this fixed rule. If the base is shorter than 8 characters, append `_`. Otherwise replace its last character with `_`. If the result still clashes, replace the last one or two characters with `1`–`99` (`CON1`, `CON2`, …). If no candidate is free, skip the file. Every rename and skip MUST be reported with the display name and the reason.
- **FR-010**: All names written MUST use only `A-Z`, `0-9`, `_`, and `-`, which are valid on all targets. No long-filename entries may be created on the export disk.
- **FR-011**: If an export name already exists on the export disk, the overwrite choice MUST decide the outcome. "Skip" is the default; "replace" is the alternative. The outcome is reported either way.
- **FR-012**: Folder exports MUST keep structure up to 16 levels and 255-byte paths, matching existing search bounds. Deeper or longer items MUST be skipped and reported.
- **FR-013**: Every export MUST end with a report that lists totals and, for each file not exported unchanged, its display name, outcome (renamed, skipped, or failed), and reason. The report MUST NOT show the extension; for example, a renamed file is shown as `CON -> CON_`.

#### Import

- **FR-014**: Import MUST go through the spec-005 import service. Every imported file gets class external-import, the import service as creator, and its type parsed from the outside name (spec 005 FR-030).
- **FR-015**: Import MUST copy content byte-for-byte and MUST apply the feature-004 base-name uniqueness rule in the destination folder. A clash is reported as "already exists" and the file is not imported.
- **FR-016**: Import MUST skip and report these as "OS housekeeping": names beginning with `._`, `.DS_Store`, `.Trashes`, `.Spotlight-V100`, `.fseventsd`, `.TemporaryItems`, `Thumbs.db`, `desktop.ini`, `System Volume Information`, and `$RECYCLE.BIN`.
- **FR-017**: A file or folder on the import disk that has long-filename entries MUST be skipped and reported as "long name not supported", identified by its short alias. Detecting such entries MUST rely only on the directory-entry attribute value, never on reading, decoding, or checksumming the long-filename entries themselves. Short-name-only entries (including those written by InferenceOS export, and lowercase 8.3 names that need no long entry) are imported normally. A skipped folder is not entered.
- **FR-018**: Import MUST refuse a source disk that holds InferenceOS-FS, or a FAT32 volume whose structures fail validation. File and folder errors MUST be reported per item, never guessed.
- **FR-019a**: The import report MUST explain how to import a long-named file: rename it on the source OS to an uppercase `NAME.EXT` of at most 8 + 3 supported characters, then import again.
- **FR-019**: The import report MUST list totals and, for each item not imported, its outside name and reason. Showing outside names, including their extensions, is permitted because those files are not yet InferenceOS files.

#### Boundary and presentation

- **FR-020**: An export or import disk MUST NOT be mounted into the ordinary VFS namespace. Only the kernel's export/import service MAY access it, through the block layer, so ordinary applications can never list extension-bearing names on it.
- **FR-021**: The export dialog, CUI command, progress display, and export report MUST NOT reveal extensions, provenance, or tags (constitution Principle VII). The written export disk is the only place extensions appear, as an explicit, user-initiated boundary crossing.
- **FR-022**: Preparing an export disk MUST format it as FAT32 with short names only. It MUST be refused for the disk holding the mounted root, and MUST require explicit confirmation when the disk holds any recognized volume.
- **FR-023**: Every write to the export disk MUST be flushed before the export reports success. Removal or failure mid-export MUST leave every reported-complete file intact and no file truncated without being reported.

#### Validation

- **FR-024**: Tests MUST cover each profile, reserved names, rename chains, overwrite choices, untyped files, folder depth limits, disk-full, mid-export failure, housekeeping skips, long names, multi-dot names, round trips, refusal of the root disk, and confirmation that no provenance bytes appear anywhere on the export disk.
- **FR-025**: The FAT32 export writer and reader MUST be written from scratch from the publicly documented FAT format. They MUST NOT create long-filename entries and MUST NOT use exFAT.

### Key Entities

- **Target Profile**: Windows, macOS, Linux, or Portable. Each is a set of naming and housekeeping rules applied on export and import.
- **Export Disk**: A non-root block device formatted as FAT32 with short names, accessed only by the export/import service.
- **Export Job**: The selected display paths, profile, export disk, and overwrite choice, plus its report.
- **Export/Import Report**: Totals plus a per-item outcome and reason. Export reports never show extensions; import reports may show outside names.

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: For a test set of at least 10 common types (for example TXT, JPG, PNG, PDF, DOC, XLS, CSV, HTM, ZIP, MP3) exported with each profile, 100% of files open in the target OS's default application for their extension on Windows, macOS, and at least one Linux distribution.
- **SC-002**: Export disks written by InferenceOS mount read-write on all three target OSes with 0 repair or "scan and fix" prompts.
- **SC-003**: In round trips of at least 50 mixed files with the Portable profile, 100% keep their base name, type, and bytes.
- **SC-004**: A byte-level scan of every test export disk finds 0 occurrences of provenance classes, creator identities, tags, or companion records.
- **SC-005**: 100% of reserved-name, clash, skip, and failure cases appear in the report; 0 files are renamed, skipped, or dropped without a report entry.
- **SC-006**: A user can export a folder for a chosen OS in at most 4 steps in File Explorer (select, export, choose OS, choose disk).
- **SC-007**: 0 extensions appear in the export dialog, CUI output, progress display, or export report.

## Assumptions

- In the demonstrator, the export disk is a second virtual disk attached in QEMU or Hyper-V. Real USB hardware support is out of scope.
- Networking, email, cloud shares, and archive formats are out of scope (FR-003). Those channels consume what the export disk holds.
- Many files created on other OSes have long names and will be skipped on import until renamed (FR-017). This is a deliberate trade-off so that no long-filename algorithm enters the project.
- Target OSes are current mainstream releases: Windows 10/11, macOS 12 or later, and Linux distributions with the standard kernel FAT driver.
- Names stay uppercase on export, as stored. All three targets display and open uppercase 8.3 names correctly.
- Opening a file "in the right application" depends on the target's own extension associations. InferenceOS guarantees the correct extension, not that the target has an application installed for it.
- Spec 005 (trusted-creator provenance and import service) is implemented first or together with this feature.

## Constitution Check *(mandatory)*

Checked against constitution 3.0.1.

- **I. Demonstrable OS scope**: **PASS** — Claims are limited to tested export/import with a FAT32 export disk on the three named targets. No networking claim is made.
- **II. Shared CUI and GUI**: **PASS** — Export and import are available in both, with the same semantics and reports (FR-001, FR-013, FR-019).
- **III. VFS-mediated storage**: **PASS with note** — Sources are read through the VFS (FR-002), and imported files are written through the VFS and import service (FR-014). The export disk is a non-ordinary volume, reached only by a kernel service through the block layer and never mounted into the ordinary namespace (FR-020). The plan must show that this service cannot bypass the VFS for InferenceOS-FS data.
- **IV. Versioned format**: **PASS** — The InferenceOS-FS format is unchanged. FAT32 is used only for separate export disks; the constitution defers FAT32 interoperability only for the root volume.
- **V. Authoritative extension and provenance companion**: **PASS** — Export uses the authoritative extension (FR-004). Provenance never leaves the system (FR-006). Import assigns external-import provenance (FR-014).
- **VI. Durable save and integrity**: **PASS** — Export success requires flush (FR-023). Import uses existing commit ordering through the import service.
- **VII. Extension- and provenance-hidden views**: **PASS** (constitution 3.0.1) — No ordinary view shows extensions (FR-021). The export disk and the import report's outside names are the boundary surfaces Principle VII now permits explicitly. Export disks are never mounted into the ordinary namespace (FR-020).
- **VIII. Application and shell mediation**: **PASS** — Applications cannot reach export disks (FR-020). Export does not interpret file contents or proprietary formats.
- **IX. Research-gated registry**: **PASS** — The registry is never exported or consulted.
- **X. Layered GUI**: **PASS** — The export dialog and report are ordinary File Explorer presentation.
- **XI. Freestanding C17**: **PASS** — The FAT32 export writer and reader are written from scratch in C, without long filenames or exFAT (FR-025).
- **Release claims**: **PASS** — SC-001 limits "opens in the right application" to the extension-association guarantee stated in the Assumptions.
