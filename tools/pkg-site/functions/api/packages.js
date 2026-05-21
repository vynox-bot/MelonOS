/**
 * MelonOS Package Registry — Cloudflare Pages Function
 * Route: /api/packages  (GET = list, POST = publish)
 *
 * Secrets required:
 *   SUPABASE_SERVICE_KEY  — service_role key (writes)
 *   SUPABASE_ANON_KEY     — anon key (reads + auth verification)
 */

const SUPABASE_HOST = 'wapjzsofpgzatnovqyyf.supabase.co';
const BUCKET        = 'melonscript-libs';
const MAX_BYTES     = 16 * 1024;

const NAME_RE    = /^[a-z][a-z0-9_]{0,30}$/;
const VERSION_RE = /^[0-9]{1,4}\.[0-9]{1,4}(\.[0-9]{1,4})?$/;

export async function onRequest(context) {
    const { request, env } = context;
    const method = request.method.toUpperCase();

    const sec = {
        'X-Content-Type-Options': 'nosniff',
        'X-Frame-Options':        'DENY',
        'Referrer-Policy':        'same-origin',
    };

    if (method === 'OPTIONS') return new Response(null, { status: 204, headers: sec });
    if (method === 'GET')     return handleList(env, sec);
    if (method === 'POST')    return handleUpload(request, env, sec);

    return new Response('Method not allowed', { status: 405, headers: sec });
}

/* ── Shared helpers ──────────────────────────────────────────────────────── */

export function authHeaders(key) {
    return { 'apikey': key, 'Authorization': `Bearer ${key}` };
}

export function sanitize(s, maxLen) {
    return String(s).replace(/[\x00-\x1F\x7F<>&"]/g, '').trim().slice(0, maxLen);
}

export function respond(obj, status, sec) {
    return new Response(JSON.stringify(obj), {
        status,
        headers: { ...sec, 'Content-Type': 'application/json' },
    });
}

export function getBearerToken(request) {
    const auth = request.headers.get('Authorization') || '';
    if (auth.startsWith('Bearer ')) return auth.slice(7);
    return null;
}

export async function verifyToken(token, env) {
    const r = await fetch(`https://${SUPABASE_HOST}/auth/v1/user`, {
        headers: {
            'apikey':        env.SUPABASE_ANON_KEY,
            'Authorization': `Bearer ${token}`,
        },
    });
    if (!r.ok) return null;
    const data = await r.json();
    return data.id ? data : null;
}

/* ── GET /api/packages ───────────────────────────────────────────────────── */
async function handleList(env, sec) {
    const r = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages?select=name,description,version,author,owner_id&order=name`,
        { headers: authHeaders(env.SUPABASE_ANON_KEY) }
    );
    const body = await r.text();
    return new Response(body, {
        status: r.status,
        headers: { ...sec, 'Content-Type': 'application/json' },
    });
}

/* ── POST /api/packages ──────────────────────────────────────────────────── */
async function handleUpload(request, env, sec) {
    const reply = (obj, status) => respond(obj, status, sec);

    /* ── Auth required ─────────────────────────────────────────────────── */
    const token = getBearerToken(request);
    if (!token) return reply({ error: 'You must be signed in to publish a library.' }, 401);
    const user = await verifyToken(token, env);
    if (!user)  return reply({ error: 'Invalid or expired session. Please sign in again.' }, 401);

    let form;
    try { form = await request.formData(); }
    catch { return reply({ error: 'Invalid form data.' }, 400); }

    /* ── 1. Validate name ──────────────────────────────────────────────── */
    const name = (form.get('name') ?? '').trim().toLowerCase();
    if (!NAME_RE.test(name)) {
        return reply({ error: 'Name must be 1–31 chars: lowercase letters, digits, underscores; must start with a letter.' }, 400);
    }

    /* ── 2. Validate version ───────────────────────────────────────────── */
    const version = (form.get('version') ?? '1.0').trim();
    if (!VERSION_RE.test(version)) {
        return reply({ error: 'Version must be digits and dots, e.g. 1.0 or 2.1.3.' }, 400);
    }

    /* ── 3. Sanitize description ───────────────────────────────────────── */
    const description = sanitize(form.get('description') ?? '', 200);
    if (!description) return reply({ error: 'Description is required.' }, 400);

    /* ── 4. Get file content ───────────────────────────────────────────── */
    let content = '';
    const fileField = form.get('file');
    const codeField = (form.get('code') ?? '').trim();

    if (fileField && fileField.size > 0) {
        if (fileField.size > MAX_BYTES) return reply({ error: `File too large — max ${MAX_BYTES / 1024} KB.` }, 400);
        content = await fileField.text();
    } else if (codeField.length > 0) {
        if (codeField.length > MAX_BYTES) return reply({ error: `Code too large — max ${MAX_BYTES / 1024} KB.` }, 400);
        content = codeField;
    } else {
        return reply({ error: 'Provide a .ms file or paste your MelonScript code.' }, 400);
    }

    if (!content.includes('fn '))  return reply({ error: 'File must define at least one function: fn name(...)  ...  end' }, 400);
    if (content.length < 10)       return reply({ error: 'File appears to be empty or invalid.' }, 400);

    /* ── 5. Check for duplicate name ───────────────────────────────────── */
    const dupResp = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages?name=eq.${encodeURIComponent(name)}&select=name`,
        { headers: authHeaders(env.SUPABASE_SERVICE_KEY) }
    );
    if (!dupResp.ok) return reply({ error: 'Could not verify name uniqueness. Try again.' }, 502);
    const existing = await dupResp.json();
    if (Array.isArray(existing) && existing.length > 0) {
        return reply({ error: `A package named "${name}" already exists.` }, 409);
    }

    /* ── 6. Upload to Supabase Storage ─────────────────────────────────── */
    const filename = `${name}.ms`;
    const storageResp = await fetch(
        `https://${SUPABASE_HOST}/storage/v1/object/${BUCKET}/${filename}`,
        {
            method:  'POST',
            headers: {
                'Authorization': `Bearer ${env.SUPABASE_SERVICE_KEY}`,
                'Content-Type':  'text/plain; charset=utf-8',
                'x-upsert':      'false',
            },
            body: content,
        }
    );
    if (!storageResp.ok) {
        if (storageResp.status === 409) return reply({ error: `File "${filename}" already exists in storage. Contact an admin.` }, 409);
        return reply({ error: 'File storage failed. Please try again.' }, 502);
    }

    /* ── 7. Insert row into packages table ─────────────────────────────── */
    const dbResp = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages`,
        {
            method:  'POST',
            headers: { ...authHeaders(env.SUPABASE_SERVICE_KEY), 'Content-Type': 'application/json', 'Prefer': 'return=minimal' },
            body: JSON.stringify({ name, description, version, filename, owner_id: user.id, author: (user.user_metadata && user.user_metadata.username) ? user.user_metadata.username : user.email.split('@')[0] }),
        }
    );
    if (!dbResp.ok) {
        /* Roll back storage upload */
        await fetch(`https://${SUPABASE_HOST}/storage/v1/object/${BUCKET}/${filename}`,
            { method: 'DELETE', headers: { 'Authorization': `Bearer ${env.SUPABASE_SERVICE_KEY}` } });
        return reply({ error: 'Failed to save package metadata. Upload rolled back.' }, 502);
    }

    return reply({ success: true, name, filename, version }, 201);
}
