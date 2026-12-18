# Feature Specification: Trusted-Creator File Typing and Provenance Companion

**Feature Branch**: `005-trusted-creator-provenance`

**Created**: 2026-12-18

**Status**: Draft (clarified 2026-12-18)

**Input**: User description: "Only trusted applications may assign a file type (extension) to a file, including a type typed in by the user through that trusted app. Replace the extension-hash companion with a provenance companion whose tag is derived from the creating application's identity and whether that application is trusted. The kernel records provenance; trust is evaluated at routing time so revocation takes effect without rewriting files; routing requires type match, provenance policy, and content validation where a validator exists; the companion keeps its commit-gate role; no performance claim from hashing; import/export, ordinary-view hiding, diagnostics, and explicit migration are defined."

## Background and Motivation

In version 1, the person creating a file chooses its type by typing an extension (`create resume.doc`).
The OS then hides that extension and treats it as authoritative. The type is therefore still a
user-declared label; it has only moved out of the visible name. Hiding a label nobody vetted can
make deception easier, which is the hidden-extension pattern long abused on other systems.

The version-1 companion stores a hash of an extension of at most three bytes that sits in the
adjacent primary record. That hash gives no measurable lookup benefit over comparing the three bytes
directly. The companion's lasting value is its role as the commit/visibility gate.

This feature keeps the extension as the authoritative statement of *what* a file is and adds an
OS-recorded statement of *who was allowed to declare it*. Routing a file to an application then
depends on both, plus content validation where available.

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Only Trusted Applications Declare File Types (Priority: P1)

As a user working in a trusted application (for example, a document editor registered by the OS),
I can save a file with the type that application produces, including a type I chose inside that
application. A file created by an untrusted application cannot claim a type that trusted handlers
will accept as genuine.

**Why this priority**: This is the core security change. Without it, the OS-owned type is only an
unvetted user label.

**Independent Test**: Using one trusted test application and one untrusted test application, create
files of the same declared type from each and confirm that only the trusted creator's file is routed
to the type's handler as a verified file.

**Acceptance Scenarios**:

1. **Given** a trusted application whose declarable types include `DOC`, **When** it creates `RESUME` with type `DOC`, **Then** the file is committed with type `DOC`, the creator recorded as that application, and provenance class "trusted-declared".
2. **Given** an untrusted application, **When** it requests creation of `RESUME` with type `DOC`, **Then** the file is committed with type `DOC` but provenance class "unverified-declared", and no ordinary interface shows the type.
3. **Given** a trusted application whose declarable types do not include `EXE`, **When** it requests creation of a file with type `EXE`, **Then** the request fails with a "type not permitted for this application" result and nothing is written.
4. **Given** any application, **When** it supplies or modifies provenance fields through an ordinary interface, **Then** the request is rejected; only the kernel writes provenance.

---

### User Story 2 - Routing Uses Type, Provenance, and Content (Priority: P1)

As a user opening a file in an application, I receive the file only if its authoritative type
matches what the application handles, its provenance satisfies policy, and its content passes the
type's validator where one exists. Otherwise I get a clear, non-revealing "unverified file" or
"unexpected format" message.

**Why this priority**: Recording provenance is useless unless the OS enforces it when it hands
files to applications.

**Independent Test**: Prepare four files of the same type: trusted-declared, unverified-declared
with valid content, unverified-declared with invalid content, and untyped. Open each in the type's
handler and in the binary-mode interface and compare the results with the routing table in FR-020.

**Acceptance Scenarios**:

1. **Given** a trusted-declared `TXT` file whose creator is still trusted, **When** the text handler requests it, **Then** the handler receives an opaque handle.
2. **Given** an unverified-declared `TXT` file whose content passes the text validator, **When** the text handler requests it, **Then** the handler receives the file, marked as unverified-but-validated in its permitted metadata.
3. **Given** an unverified-declared `TXT` file containing non-text bytes, **When** the text handler requests it, **Then** the request fails with "unexpected format" and the handler receives no content.
4. **Given** an unverified-declared file of a type with no validator, **When** a handler for that type requests it, **Then** the request fails with "unverified file" unless the user explicitly promotes it (User Story 4).
5. **Given** an untyped file, **When** any type handler requests it, **Then** it is not offered; it remains accessible through the binary-mode interface only.

---

### User Story 3 - Revoking Trust Takes Effect Without Rewriting Files (Priority: P2)

As the administrator of the system image, I can revoke an application's trust (or update its
declarable types), and existing files it created are routed under the new policy immediately,
without the filesystem rewriting those files.

**Why this priority**: Trust changes over time. Freezing a trusted/untrusted bit into each file at
creation would make revocation impossible without a full-volume rewrite.

**Independent Test**: Create several files with a trusted test application, revoke its trust, then
open those files and confirm that they follow the unverified routing rules while their on-disk
records are byte-for-byte unchanged.

**Acceptance Scenarios**:

1. **Given** 100 trusted-declared files from application A, **When** A is revoked and the files are opened, **Then** each is routed as unverified-declared and no directory record or content sector changes.
2. **Given** application A is reinstated, **When** the same files are opened, **Then** they route as trusted-declared again.
3. **Given** a registry entry for A is removed and its identity later reused by a different application B, **When** A's old files are opened, **Then** they are not treated as created by B (the generation check fails) and route as unverified.

---

### User Story 4 - Promote an Unverified File Explicitly (Priority: P2)

As a user, I can turn an unverified or imported file into a verified one by re-saving it from a
trusted application that may declare its type, or by an explicit "verify" action that runs the
type's content validator. Opening a file never silently promotes it.

**Why this priority**: Without a promotion path, every imported document would stay unusable by
strict handlers forever.

**Independent Test**: Import a valid text file, run the verify action, and confirm that the
provenance class changes to "validator-promoted" while content and name are unchanged. Repeat with
invalid content and confirm that nothing changes.

**Acceptance Scenarios**:

1. **Given** an unverified-declared `TXT` file with valid text, **When** the user runs the verify action, **Then** its companion is rewritten under commit ordering with class "validator-promoted" and the validator recorded as creator.
2. **Given** the same file with invalid content, **When** the user runs verify, **Then** the action fails with "unexpected format" and no record changes.
3. **Given** an unverified-declared `DOC` file, **When** a trusted application that may declare `DOC` saves it, **Then** provenance becomes trusted-declared with that application as creator.

---

### User Story 5 - Import and Export Across the Volume Boundary (Priority: P3)

As a user moving files into or out of InferenceOS-FS, imported files arrive marked
"external/unverified" and exported files regain a conventional `NAME.EXT` filename so that other
systems can still recognize them.

**Why this priority**: Every outside system carries type in the name. The boundary must be explicit
or hidden types leak or get lost.

**Independent Test**: Import `REPORT.TXT`, `PHOTO.JPG.EXE`, and `NOEXT` through the import path.
Inspect their provenance with diagnostics, export them, and compare the exported names with FR-031.

**Acceptance Scenarios**:

1. **Given** an outside file `REPORT.TXT`, **When** it is imported, **Then** it is stored with type `TXT`, class "external-import", and creator "import service".
2. **Given** an outside file `PHOTO.JPG.EXE` (multiple dots), **When** it is imported, **Then** it is rejected with a "name not representable" result rather than silently picking either extension.
3. **Given** an outside file with no extension, **When** it is imported, **Then** it is stored untyped.
4. **Given** a stored file displayed as `REPORT` with type `TXT`, **When** it is exported, **Then** the exported name is `REPORT.TXT`; an untyped file exports with no extension.

---

### User Story 6 - Ordinary Views Stay Extension- and Provenance-Hidden (Priority: P3)

As a user browsing files, I keep seeing extension-hidden names and type icons. File Explorer and
`dir` may show a trust indicator (for example, an "unverified" badge) but never the extension,
creator identity, or provenance tag. Privileged diagnostics show everything.

**Why this priority**: This preserves the existing presentation contract and adds a user-safe
signal that helps against deception.

**Independent Test**: List a directory containing files of every provenance class in CUI, File
Explorer, and the application enumeration contract, and confirm that only the permitted indicator
appears. Then run `fileinfo` and confirm that diagnostics show creator, class, generation, tag, and
validation status.

**Acceptance Scenarios**:

1. **Given** files of each provenance class, **When** they are listed by `dir` or File Explorer, **Then** each shows its display name, icon, and at most a coarse trust indicator (verified / unverified / untyped).
2. **Given** the same files, **When** enumerated through the application contract, **Then** no extension, creator identity, tag, or raw record is present.
3. **Given** the privileged diagnostic `fileinfo`, **When** it inspects a file, **Then** it reports extension, provenance class, creator identity and generation, current trust evaluation, tag algorithm, tag validity, and association status.

---

### Edge Cases

- An application's trust is revoked while it has a file open for writing: the in-progress save commits with the creator's trust as evaluated at commit time; if the application is revoked by then, the file commits as unverified-declared.
- A trusted application tries to declare a type outside its declarable list: rejected before any write (FR-006).
- A base-name-only rename by any caller keeps type and provenance unchanged; only the association checksum, tag, and CRC are recomputed.
- An extension-changing rename is a type declaration: it follows the same trust rules as creation, so an untrusted caller produces an unverified-declared result.
- Copying a file inside the volume: the copy keeps type; its provenance becomes the copying caller's class, so a trusted file copied by an untrusted application becomes unverified-declared.
- The trusted-application registry is missing or corrupt at boot: every file routes as if no creator is trusted (fail closed); binary-mode access and diagnostics keep working.
- The provenance tag fails verification (corruption, or a raw-disk edit that did not recompute the tag): the file is not exposed as healthy, matching current companion-failure behavior. A raw-disk edit that recomputes the tag is not detected (FR-015).
- A user creates `NOTES.TXT` at the CUI and then runs `cat NOTES`: the file is unverified-declared, the text validator passes, and the content is shown (FR-009, FR-020).
- Crash during promotion: the file stays in its prior provenance state or becomes a detectable incomplete pair; it is never left looking promoted with an unverified tag.
- A volume formatted with companion record version 1 or 2 is mounted: it is rejected and must be reformatted (FR-040).
- Two applications with the same display name: identity is the OS-assigned identity and generation, never the name.

## Clarifications

### Session 2026-12-18

- Q: Is the CUI a trusted creator? → A: No. The CUI is untrusted; its typed files are unverified-declared (FR-009).
- Q: What kind of provenance tag? → A: An unkeyed integrity digest (FNV-1a-64) that detects corruption only; a keyed tag held outside the volume may come later in a new specification (FR-014, FR-015).
- Q: How are existing volumes handled? → A: Rejected at mount; they must be reformatted (FR-040).

## Requirements *(mandatory)*

### Functional Requirements

#### Trusted-application registry

- **FR-001**: The OS MUST maintain a Trusted Application Registry, controlled only by the OS. Each entry has an OS-assigned application identity, a generation number, a display name, a trust state (trusted or revoked), and a list of declarable types.
- **FR-002**: Ordinary applications MUST NOT read or modify the registry. Changes MUST go through a privileged administrative path.
- **FR-003**: Reusing a retired application identity MUST increment its generation so that files declared under the old generation never inherit the new application's trust.

#### Declaring types

- **FR-004**: The kernel MUST record the creator identity, generation, and provenance class on every create, type-changing rename, copy, import, promotion, and save that changes type. Callers MUST NOT supply these values.
- **FR-005**: A caller that is trusted at commit time MAY create or change a file's type only to a type in its declarable list. The result has class "trusted-declared".
- **FR-006**: A trusted caller requesting a type outside its declarable list MUST be rejected with "type not permitted for this application" before any write.
- **FR-007**: An untrusted or revoked caller MAY create typed files. Each result MUST have class "unverified-declared".
- **FR-008**: Any caller MAY create untyped files (extension length 0). The result has class "untyped".
- **FR-009**: The CUI is an untrusted creator. A typed file created or retyped by `create`, `write`, or `rename` MUST have class unverified-declared, and an extensionless file MUST have class untyped. CUI commands that read through a validator (for example `cat` on a `TXT` file) keep working under the FR-020 rules. The CUI MUST provide a `verify <display-path>` command for the FR-024 promotion action.

#### Provenance companion (on-disk)

- **FR-010**: The version-2 extension-hash companion MUST be replaced by a version-3 provenance companion. It occupies the same 32-byte slot immediately before its primary record and keeps every pairing, cluster-boundary, and visibility rule of the current format.
- **FR-011**: The version-3 companion layout (little-endian) MUST be:

  | Offset | Size | Field | Meaning |
  |---|---:|---|---|
  | `0x00` | 1 | RecordType | `0xF2` (distinct from version-2 `0xF1`) |
  | `0x01` | 1 | RecordVersion | `3` |
  | `0x02` | 1 | TagAlgorithmId | Per FR-014 |
  | `0x03` | 1 | Flags | Bit 0 committed; bits 1..7 zero |
  | `0x04` | 1 | ExtensionLength | `0..3`; MUST equal the primary's extension length |
  | `0x05` | 1 | ProvenanceClass | `0` untyped, `1` trusted-declared, `2` unverified-declared, `3` external-import, `4` validator-promoted; others invalid |
  | `0x06` | 1 | PrimaryNameChecksum | Low byte of CRC-32/ISO-HDLC over the primary's 11 name bytes |
  | `0x07` | 1 | TrustHint | Non-authoritative cached trust result; MUST NOT be used for routing |
  | `0x08` | 4 | CreatorAppId | OS-assigned identity; reserved values identify the import service and each content validator |
  | `0x0C` | 2 | CreatorGeneration | Registry generation at declaration time |
  | `0x0E` | 2 | Reserved0 | Zero |
  | `0x10` | 8 | ProvenanceTag | Per FR-013 and FR-014 |
  | `0x18` | 4 | RecordCRC32 | CRC-32/ISO-HDLC over the record with this field zeroed |
  | `0x1C` | 4 | Reserved1 | Zero |

- **FR-012**: The companion MUST NOT store any hash of the extension. Type identity comes only from exact comparison of the primary record's extension bytes and length.
- **FR-013**: The kernel MUST compute the ProvenanceTag over the 11 primary name bytes, ExtensionLength, ProvenanceClass, CreatorAppId, and CreatorGeneration. A tag mismatch MUST make the pair unhealthy, the same way a hash mismatch does today.
- **FR-014**: TagAlgorithmId `1` is an unkeyed FNV-1a-64 digest (offset basis `0xCBF29CE484222325`, prime `0x00000100000001B3`) over this 19-byte sequence: the 11 primary name bytes, ExtensionLength, ProvenanceClass, CreatorAppId (4 bytes, little-endian), and CreatorGeneration (2 bytes, little-endian). The 64-bit result is stored little-endian at `0x10`. All other identifiers are reserved; a future keyed tag held outside the data volume MUST use a new identifier through a new specification. Published test vectors MUST cover each provenance class.
- **FR-015**: Documentation MUST state that the version-3 tag detects corruption and accidental or inconsistent edits only. Anyone able to write the raw volume can recompute the tag and forge provenance. Provenance enforcement therefore protects against applications running under InferenceOS, not against raw-disk or diagnostic access, consistent with "extension hiding is not secrecy".
- **FR-016**: The superblock MUST change as follows: CompanionRecordVersion becomes `3`. The byte at `0x043` is renamed `ProvenanceTagAlgorithmId` and MUST equal every companion's TagAlgorithmId. FormatVersion becomes `2`. Every other field stays as in version 1.
- **FR-017**: Ordering MUST be preserved. An uncommitted companion is still the visibility fence for create, save, rename, delete, and promotion, with the same barrier sequence as version 1. Promotion rewrites only the companion: uncommitted -> barrier -> recomputed committed companion -> barrier.

#### Routing

- **FR-018**: The OS MUST evaluate a file's effective trust at routing time from its stored provenance and the current registry, never from TrustHint.
- **FR-019**: A file has effective status "verified" when (a) its class is trusted-declared, its creator is currently trusted at the stored generation, and its type is in that creator's current declarable list; or (b) its class is validator-promoted and its type's validator still exists. Otherwise it is "unverified" or "untyped".
- **FR-020**: A type handler requesting a file MUST receive it only if the authoritative extension matches exactly and one of these holds:

  | Effective status | Validator exists for type | Result |
  |---|---|---|
  | verified | either | delivered |
  | unverified | yes, content passes | delivered, flagged unverified-but-validated |
  | unverified | yes, content fails | "unexpected format" |
  | unverified | no | "unverified file" |
  | untyped | — | not offered to type handlers |

- **FR-021**: Binary-mode access MUST remain available for every healthy file regardless of type or provenance, and MUST NOT reveal type or provenance.
- **FR-022**: The existing text validation used by `cat` and `append` MUST become the registered validator for `TXT`. Validators MUST be read-only, bounded, and unable to change provenance except through the explicit promotion action.
- **FR-023**: Opening a file MUST NOT change its provenance.

#### Promotion

- **FR-024**: An unprivileged "verify" action MUST let a user ask the OS to run the type's validator on an unverified file. On success the class becomes validator-promoted and the creator becomes the validator's reserved identity. On failure nothing changes.
- **FR-025**: A trusted application that may declare a file's type and saves the file MUST produce class trusted-declared with itself as creator.

#### Search and registry

- **FR-026**: `search <extension>` MUST compare authoritative extension bytes and length exactly, with no hash prefilter. Results stay extension-hidden and bounded as today.
- **FR-027**: The Extension Registry MUST remain optional, non-authoritative, disabled by default, and research-gated. Its record MUST drop the extension-hash field (registry record version `2`, that field reserved as zero). No performance benefit may be claimed without the matched benchmark gate.
- **FR-028**: README and documentation MUST no longer claim that hashing speeds up type lookup.

#### Import and export

- **FR-029**: Every path that brings a file into an InferenceOS-FS volume from outside it MUST go through an import service. The import service assigns class external-import, its reserved creator identity, and a type parsed from the outside name.
- **FR-030**: An outside name with exactly one dot and a valid 8.3 form is imported with that extension. A name with no dot is imported untyped. A name with multiple dots, an unsupported character, or a part that is too long MUST be rejected with "name not representable", never truncated or guessed.
- **FR-031**: Export MUST write `BASE.EXT` for typed files and `BASE` for untyped files, using the authoritative extension. Provenance MUST NOT be exported.

#### Presentation

- **FR-032**: Ordinary CUI listings, File Explorer, and application enumeration MUST NOT reveal extension, creator identity, generation, class, tag, or TrustHint.
- **FR-033**: Ordinary views MAY show a coarse trust indicator with exactly three values (verified, unverified, untyped), derived from FR-019 at listing time.
- **FR-034**: The privileged `fileinfo` diagnostic MUST report extension, class, creator identity and generation, the creator's current registry state, current effective status, tag algorithm, tag validity, and association status.

#### Validation and migration

- **FR-035**: Pair validation MUST require: valid type, version, algorithm, flags, class, reserved bytes, and CRC; the committed bit; immediate precedence of a valid primary; matching ExtensionLength; a matching PrimaryNameChecksum; and a valid ProvenanceTag. Untyped class MUST pair only with an extension length of 0, and every other class with a length of 1..3.
- **FR-036**: A healthy pair whose creator is unknown to the registry MUST remain healthy and route as unverified. Registry state affects routing, never filesystem health.
- **FR-037**: Build-time assertions MUST fix the size and every offset of the version-3 companion and the changed superblock fields.
- **FR-038**: Tests MUST cover create, save, base rename, type-changing rename, copy, delete, promotion, import, export, interruption at every barrier, tag mismatch, unknown creator, generation reuse, revocation, and reinstatement.
- **FR-039**: All arithmetic and traversal limits of version 1 MUST still apply. The 50,000,000,000-byte minimum capacity is unchanged.
- **FR-040**: A volume whose superblock declares FormatVersion 1 or companion version 1 or 2 MUST be rejected at mount with a diagnostic reason stating that it uses an older format and must be reformatted with `format <diskN>`. It MUST NOT be read, migrated, or reinterpreted. No migration tool is provided.

### Key Entities

- **Trusted Application Registry Entry**: OS-assigned identity, generation, display name, trust state, and declarable types. It is controlled only by the OS and is the sole source of current trust.
- **Provenance Companion (v3)**: A 32-byte record paired with each regular file's primary record. It holds class, creator identity and generation, tag, association checksum, and commit flag, and remains the visibility fence.
- **Provenance Class**: Untyped, trusted-declared, unverified-declared, external-import, or validator-promoted. It records how the type was declared; it does not by itself say whether the file is trusted now.
- **Effective Status**: Verified, unverified, or untyped. It is computed at routing time from provenance plus the current registry and is never stored as authoritative.
- **Content Validator**: A read-only, bounded checker registered for a type, with a reserved creator identity used when it promotes a file.
- **Import Service**: The single entry point for outside files, with a reserved creator identity.

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: In a test suite of at least 50 attempts across all declared types, 0 files created by an untrusted application are delivered to a type handler as verified without passing that type's validator.
- **SC-002**: After a trusted application is revoked, 100% of its previously created files route as unverified on the next request, with 0 bytes changed in their directory records or content.
- **SC-003**: Across CUI listings, File Explorer, and application enumeration for a directory containing every provenance class, 0 occurrences of extension, creator identity, generation, class name, or tag appear; only the three-value trust indicator is visible.
- **SC-004**: For interruptions injected at every barrier of create, save, rename, delete, and promotion, 100% of outcomes are either the prior valid state or a detectable incomplete state; none is a healthy file with mismatched provenance.
- **SC-005**: 100% of imported outside names with multiple dots are rejected, and 100% of exported typed files carry exactly their authoritative extension.
- **SC-006**: A user can promote a valid imported text file to verified in one action, and invalid content is refused 100% of the time with no state change.
- **SC-007**: Published documentation makes no lookup-performance claim based on hashing and states the tag's exact tamper-detection scope.

## Assumptions

- The Trusted Application Registry for the demonstrator is built into the OS image and changed by a privileged administrative command. Signed application packages and runtime installation are out of scope.
- Applications are identified by the OS when it launches them; self-declared names are never trusted.
- Only `TXT` has a content validator initially. Other types have no validator, so unverified files of those types need trusted re-save or another validator before handlers accept them.
- In the demonstrator, the "import service" covers host-side image staging and any future removable-media or network path. Networking itself remains deferred.
- The CUI being untrusted is intentional: typing a type at a prompt is exactly the unvetted declaration this feature exists to mark. Users promote such files with `verify` or by re-saving them from a trusted application.
- Existing demo volumes and Hyper-V/QEMU data disks will be reformatted after this change; their files are not preserved.
- The three-value trust indicator is acceptable to display because it reveals neither extension nor creator.
- The base-name uniqueness rule from feature 004 is unchanged.

## Constitution Check *(mandatory)*

Checked against constitution 3.0.0 (amended 2026-12-18 for this feature).

- **I. Demonstrable OS scope**: **PASS** — Claims are limited to the tested routing, provenance, and migration behavior. No multi-user or hardened-security claim is made.
- **II. Shared CUI and GUI**: **PASS** — Both use the same routing and indicators. The CUI is an untrusted creator (FR-009) but keeps full create, read, write, rename, delete, verify, and diagnostic ability, so standalone recovery is unaffected.
- **III. VFS-mediated storage**: **PASS** — Provenance is written only by the kernel below the VFS. Applications never touch raw records (FR-004, FR-032).
- **IV. Versioned format**: **PASS** — FormatVersion 2, companion version 3, new record type, a fully defined tag algorithm, and build-time assertions (FR-011, FR-014, FR-016, FR-037). Older volumes are rejected, never reinterpreted (FR-040).
- **V. Authoritative Extension and Provenance Companion (NON-NEGOTIABLE)**: **PASS** (constitution 3.0.0) — The primary record stays authoritative and type identity uses exact extension comparison (FR-012). The companion carries kernel-written provenance with a defined tag and threat scope (FR-004, FR-011, FR-013 to FR-015).
- **VI. Durable save and integrity (NON-NEGOTIABLE)**: **PASS** — The uncommitted-companion fence and barrier ordering are preserved and extended to promotion (FR-017, SC-004). Tag, association, and class mismatches make a pair unhealthy (FR-035).
- **VII. Extension- and provenance-hidden views**: **PASS** — Extensions and provenance stay hidden; only the three-value indicator is shown (FR-032, FR-033). Diagnostics reveal everything (FR-034).
- **VIII. Application and shell mediation**: **PASS** — This strengthens the principle: OS-controlled type selection now also checks who declared the type (FR-018 to FR-021).
- **IX. Research-gated registry**: **PASS** — The registry is still optional, non-authoritative, and benchmark-gated; only its hash field is dropped (FR-027).
- **X. Layered GUI**: **PASS** — The indicator is presentation only; no dependency direction changes.
- **XI. Freestanding C17**: **PASS** — No new language, runtime, or assembly requirement. The tag algorithm is implemented in C.
- **Release claims**: **PASS** — FR-015 and FR-028 remove the performance claim and bound the tamper-detection claim.
