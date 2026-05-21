# MelonOS Package System — How to Add New Libraries

Libraries are MelonScript (`.ms`) files distributed through `pkg install` in the MelonOS terminal.
They are stored in a Supabase project — one database table for metadata, one storage bucket for the
actual file content.

---

## Prerequisites

- Access to the Supabase project: `wapjzsofpgzatnovqyyf.supabase.co`
- A working `.ms` library file

---

## Step 1 — Write the library

Write a standard MelonScript file.  Every public function will be available to scripts that do
`import "yourlib"`.

**Rules / gotchas:**
- Strings are capped at ~96 chars inside the interpreter.
- No nested imports (a library cannot `import` another library).
- Keep the file under ~4 KB (the download buffer is 4096 bytes).
- Use only builtins: `print`, `len`, `str`, `at`, `push`, `pop`, `readfile`, `writefile`, `http_get`.
- Prefix private helper functions with `_` by convention (there is no real scoping).

**Template:**
```
# mylib.ms — Short description
# Import with:  import "mylib"

fn my_function(arg)
  # ...
  return arg
end
```

---

## Step 2 — Upload the file to Supabase Storage

1. Open the Supabase dashboard → **Storage** → bucket **`melonscript-libs`**.
2. Click **Upload file** and select your `.ms` file.
3. Make sure the bucket is set to **Public** (the OS fetches it without auth).
4. Note the exact filename — e.g. `mylib.ms`.  This must match what you put in the database.

---

## Step 3 — Add a row to the `packages` table

Open the Supabase dashboard → **Table Editor** → table **`packages`**.

Add a row with these columns:

| column        | type   | example value              |
|---------------|--------|----------------------------|
| `name`        | text   | `mylib`                    |
| `description` | text   | `My helper library`        |
| `version`     | text   | `1.0`                      |
| `filename`    | text   | `mylib.ms`                 |

- `name` is what the user types: `pkg install mylib`
- `filename` is the exact object name in the storage bucket (case-sensitive)
- `version` is displayed in `pkg list` and `pkg info`

---

## Step 4 — Test in MelonOS

Boot MelonOS and open the terminal:

```
pkg list                   # should show your new package
pkg info mylib             # shows name / version / description / filename
pkg install mylib          # downloads to /system/MelonScript/libs/mylib.ms
```

Then in any `.ms` file or the `script` command:

```
import "mylib"
print(my_function("hello"))
```

---

## Storage bucket setup (one-time)

If the `melonscript-libs` bucket does not exist yet:

1. Supabase dashboard → **Storage** → **New bucket**
2. Name: `melonscript-libs`
3. Toggle **Public bucket** ON
4. Click **Create**

No RLS policies are needed for a public bucket — the OS reads files anonymously.

---

## packages table schema (one-time)

If the table does not exist yet, run this in the Supabase SQL editor:

```sql
create table packages (
  id          bigint generated always as identity primary key,
  name        text not null unique,
  description text not null default '',
  version     text not null default '1.0',
  filename    text not null
);

-- Allow anonymous reads (needed by the OS)
alter table packages enable row level security;
create policy "public read" on packages for select using (true);
```
