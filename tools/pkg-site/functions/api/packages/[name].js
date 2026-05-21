/**
 * /api/packages/:name
 * PUT    — update description / version / code  (owner only)
 * DELETE — remove package                        (owner only)
 */

import {
    authHeaders, sanitize, respond, getBearerToken, verifyToken,
} from '../packages.js';

const SUPABASE_HOST = 'wapjzsofpgzatnovqyyf.supabase.co';
const BUCKET        = 'melonscript-libs';
const MAX_BYTES     = 16 * 1024;
const VERSION_RE    = /^[0-9]{1,4}\.[0-9]{1,4}(\.[0-9]{1,4})?$/;
const NAME_RE       = /^[a-z][a-z0-9_]{0,30}$/;

export async function onRequest(context) {
    const { request, env, params } = context;
    const method = request.method.toUpperCase();
    const name   = params.name;

    const sec = {
        'X-Content-Type-Options': 'nosniff',
        'X-Frame-Options':        'DENY',
        'Referrer-Policy':        'same-origin',
    };

    if (!NAME_RE.test(name))    return respond({ error: 'Invalid package name.' }, 400, sec);
    if (method === 'OPTIONS')   return new Response(null, { status: 204, headers: sec });
    if (method === 'GET')       return handleGet(env, sec, name);

    /* All mutating operations require auth */
    const token = getBearerToken(request);
    if (!token) return respond({ error: 'Authentication required.' }, 401, sec);
    const user = await verifyToken(token, env);
    if (!user)  return respond({ error: 'Invalid or expired session.' }, 401, sec);

    if (method === 'PUT')    return handleUpdate(request, env, sec, name, user.id);
    if (method === 'DELETE') return handleDelete(env, sec, name, user.id);

    return respond({ error: 'Method not allowed.' }, 405, sec);
}

/* ── GET /api/packages/:name ─────────────────────────────────────────────── */
async function handleGet(env, sec, name) {
    const r = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages?name=eq.${encodeURIComponent(name)}&select=name,description,version,author,filename,owner_id`,
        { headers: authHeaders(env.SUPABASE_ANON_KEY) }
    );
    if (!r.ok) return respond({ error: 'Failed to fetch package.' }, 502, sec);
    const rows = await r.json();
    if (!Array.isArray(rows) || rows.length === 0) return respond({ error: 'Package not found.' }, 404, sec);
    return respond(rows[0], 200, sec);
}

/* ── Fetch the package and verify ownership ──────────────────────────────── */
async function getOwnedPackage(env, name, userId) {
    const r = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages?name=eq.${encodeURIComponent(name)}&select=owner_id,filename`,
        { headers: authHeaders(env.SUPABASE_SERVICE_KEY) }
    );
    if (!r.ok) return null;
    const rows = await r.json();
    if (!Array.isArray(rows) || rows.length === 0) return null;
    const pkg = rows[0];
    if (pkg.owner_id !== userId) return null;   /* not the owner */
    return pkg;
}

/* ── PUT /api/packages/:name ─────────────────────────────────────────────── */
async function handleUpdate(request, env, sec, name, userId) {
    const pkg = await getOwnedPackage(env, name, userId);
    if (!pkg) return respond({ error: 'Package not found or you do not own it.' }, 403, sec);

    let form;
    try { form = await request.formData(); }
    catch { return respond({ error: 'Invalid form data.' }, 400, sec); }

    const version     = (form.get('version')     ?? '').trim();
    const description = sanitize(form.get('description') ?? '', 200);

    if (version && !VERSION_RE.test(version)) {
        return respond({ error: 'Invalid version format.' }, 400, sec);
    }

    /* Optional new code */
    let newContent = null;
    const fileField = form.get('file');
    const codeField = (form.get('code') ?? '').trim();

    if (fileField && fileField.size > 0) {
        if (fileField.size > MAX_BYTES) return respond({ error: 'File too large.' }, 400, sec);
        newContent = await fileField.text();
    } else if (codeField.length > 0) {
        if (codeField.length > MAX_BYTES) return respond({ error: 'Code too large.' }, 400, sec);
        newContent = codeField;
    }

    if (newContent !== null && !newContent.includes('fn ')) {
        return respond({ error: 'Code must define at least one function.' }, 400, sec);
    }

    /* Update storage file if new content provided */
    if (newContent !== null) {
        const sr = await fetch(
            `https://${SUPABASE_HOST}/storage/v1/object/${BUCKET}/${pkg.filename}`,
            {
                method:  'PUT',
                headers: {
                    'Authorization': `Bearer ${env.SUPABASE_SERVICE_KEY}`,
                    'Content-Type':  'text/plain; charset=utf-8',
                },
                body: newContent,
            }
        );
        if (!sr.ok) return respond({ error: 'Failed to update file in storage.' }, 502, sec);
    }

    /* Update DB metadata */
    const patch = {};
    if (version)     patch.version     = version;
    if (description) patch.description = description;

    if (Object.keys(patch).length > 0) {
        const dr = await fetch(
            `https://${SUPABASE_HOST}/rest/v1/packages?name=eq.${encodeURIComponent(name)}`,
            {
                method:  'PATCH',
                headers: { ...authHeaders(env.SUPABASE_SERVICE_KEY), 'Content-Type': 'application/json', 'Prefer': 'return=minimal' },
                body:    JSON.stringify(patch),
            }
        );
        if (!dr.ok) return respond({ error: 'Failed to update metadata.' }, 502, sec);
    }

    return respond({ success: true }, 200, sec);
}

/* ── DELETE /api/packages/:name ──────────────────────────────────────────── */
async function handleDelete(env, sec, name, userId) {
    const pkg = await getOwnedPackage(env, name, userId);
    if (!pkg) return respond({ error: 'Package not found or you do not own it.' }, 403, sec);

    /* Delete file from storage (best-effort — proceed even if it fails) */
    await fetch(
        `https://${SUPABASE_HOST}/storage/v1/object/${BUCKET}/${pkg.filename}`,
        { method: 'DELETE', headers: { 'Authorization': `Bearer ${env.SUPABASE_SERVICE_KEY}` } }
    );

    /* Delete DB row */
    const dr = await fetch(
        `https://${SUPABASE_HOST}/rest/v1/packages?name=eq.${encodeURIComponent(name)}`,
        {
            method:  'DELETE',
            headers: { ...authHeaders(env.SUPABASE_SERVICE_KEY), 'Prefer': 'return=minimal' },
        }
    );
    if (!dr.ok) return respond({ error: 'Failed to delete package record.' }, 502, sec);

    return respond({ success: true }, 200, sec);
}
