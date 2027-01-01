"""Push messages through a Gotify server (gotify.net): a build finished, failed or was stopped.
The server's address and an application token (Gotify: Apps → create application) come from the settings or GOTIFY_URL / GOTIFY_TOKEN.
A message that cannot be sent never touches the build: send() returns the reason, the caller logs it."""
import httpx

DEFAULT_OK, DEFAULT_FAIL, STOPPED = 5, 8, 2


class GotifyError(Exception):
    pass


def configured(st):
    return bool((st.get('gotify_url') or '').strip() and st.get('gotify_token'))


def prio(st, key, default):
    try: return max(0, min(10, int(st.get(key, default))))
    except (TypeError, ValueError): return default


def send(st, title, message, priority, timeout=15):
    """POST <url>/message with the app token; raises GotifyError with the reason"""
    url = (st.get('gotify_url') or '').strip().rstrip('/')
    if not url or not st.get('gotify_token'): raise GotifyError('Gotify address or app token missing')
    if not url.startswith(('http://', 'https://')): url = 'https://' + url
    try:
        r = httpx.post(f'{url}/message', headers={'X-Gotify-Key': st['gotify_token']}, timeout=timeout,
                       json={'title': title, 'message': message, 'priority': priority, 'extras': {'client::display': {'contentType': 'text/plain'}}})
    except httpx.HTTPError as e: raise GotifyError(f'{url}: {e}') from None
    if r.status_code == 401 or r.status_code == 403: raise GotifyError(f'{url}: the app token was refused ({r.status_code})')
    if r.status_code >= 400: raise GotifyError(f'{url}: HTTP {r.status_code} {r.text[:200]}')
    return url


def duration(secs):
    secs = int(secs or 0); h, m = divmod(secs // 60, 60)
    return f'{h} h {m} min' if h else f'{m} min {secs % 60} s' if m < 10 else f'{m} min'


def build_message(job):
    """(title, message, priority key, default priority) for a build job that ended, None for other jobs"""
    if job.kind != 'build': return None
    game = (job.meta or {}).get('game', '?')
    took = duration((job.ended or 0) - (job.started if job.started is not None else (job.ended or 0)))
    if job.state == 'done':
        r = job.result or {}
        lines = [f'{r.get("ipa", "IPA")} ({(r.get("size") or 0) / 2**30:.2f} GB) in {took}']
        dav = (job.meta or {}).get('dav')
        if dav: lines.append(f'ipa-source: {dav}')
        return f'✓ {game}', '\n'.join(lines), 'gotify_prio_ok', DEFAULT_OK
    if job.state == 'stopped':
        return f'■ {game} stopped', f'stopped after {took}', None, STOPPED
    stage = (job.stage or {}).get('name') or '?'
    step = (job.stage or {}).get('step')
    where = f'{stage}: {step}' if step else stage
    reasons = [r for r in (getattr(job, 'last_red', None), job.error) if r] or ['unknown error']
    return f'✗ {game} failed', f'at {where} after {took}\n' + '\n'.join(r[:400] for r in dict.fromkeys(reasons)), 'gotify_prio_fail', DEFAULT_FAIL
