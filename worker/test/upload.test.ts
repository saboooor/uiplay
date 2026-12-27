import { expect, it, vi } from 'vitest';
import worker from '../src';

async function upload(body?: string | Uint8Array<ArrayBuffer>) {
  const put = vi.fn().mockResolvedValue({});
  const env = {
    APP_SECRET: 'test-client',
    AUTH_TOKEN: 'test-server',
    R2_URL: 'https://art.test',
    BUCKET: { put },
  } as unknown as Env;
  const auth = await worker.fetch(
    new Request('https://worker.test/auth?device_id=test', {
      method: 'POST',
      headers: { 'X-App-Secret': env.APP_SECRET },
    }),
    env
  );
  expect(auth.status).toBe(200);
  const request = new Request('https://worker.test/upload?device_id=test', {
    method: 'POST',
    headers: { Authorization: 'Bearer ' + (await auth.text()) },
    body,
  });
  return { env, request, put };
}

it.each([undefined, ''])(
  'rejects empty artwork (%j) before writing',
  async (body) => {
    const { request, env, put } = await upload(body);
    const response = await worker.fetch(request, env);
    expect(response.status).toBe(400);
    expect(response.headers.get('Access-Control-Allow-Origin')).toBe('*');
    expect(put).not.toHaveBeenCalled();
  }
);

it('handles an unreadable body without replacing the previous artwork', async () => {
  const { request, env, put } = await upload('image');
  await request.arrayBuffer();
  const response = await worker.fetch(request, env);
  expect(response.status).toBe(400);
  expect(put).not.toHaveBeenCalled();
});

it('returns an error without exposing storage details when R2 fails', async () => {
  const { request, env, put } = await upload('image');
  put.mockRejectedValueOnce(new Error('internal bucket details'));
  const response = await worker.fetch(request, env);
  expect(response.status).toBe(503);
  expect(response.headers.get('Access-Control-Allow-Origin')).toBe('*');
  expect(await response.text()).not.toContain('internal bucket details');
});

it('returns a public URL after writing the complete artwork', async () => {
  const { request, env, put } = await upload('image');
  const response = await worker.fetch(request, env);
  expect(response.status).toBe(200);
  expect(put).toHaveBeenCalledWith(
    'artworks/test/albumart.png',
    new TextEncoder().encode('image').buffer,
    { httpMetadata: { contentType: 'image/png' } }
  );
  const url = new URL(await response.text());
  expect(url.origin).toBe(env.R2_URL);
  expect(url.pathname).toBe('/artworks/test/albumart.png');
  expect(url.searchParams.get('t')).toBeTruthy();
});

it('stores JPEG covers with their actual media type even for older clients', async () => {
  const jpeg = new Uint8Array([0xff, 0xd8, 0xff, 0xe0, 0, 16]);
  const { request, env, put } = await upload(jpeg);
  request.headers.set('Content-Type', 'image/png');
  const response = await worker.fetch(request, env);
  expect(response.status).toBe(200);
  expect(put).toHaveBeenCalledWith(
    'artworks/test/albumart.png',
    jpeg.buffer,
    { httpMetadata: { contentType: 'image/jpeg' } }
  );
});
