import { expect, it } from 'vitest';
import worker from '../src';

const appSecret = 'test-client';
const url = 'https://worker.test';
function post(route: string, headers: Record<string, string> = {}) {
  return new Request(url + route, { method: 'POST', headers });
}

it.each([undefined, '', '  '])(
  'refuses to issue or verify device keys without a configured token (%j)',
  async (token) => {
    const env = { APP_SECRET: appSecret, AUTH_TOKEN: token } as Env;
    const auth = post('/auth?device_id=test', { 'X-App-Secret': appSecret });
    const upload = post('/upload?device_id=test');
    for (const request of [auth, upload]) {
      const response = await worker.fetch(request, env);
      expect(response.status).toBe(503);
      expect(response.headers.get('Access-Control-Allow-Origin')).toBe('*');
    }
  }
);

it('still checks the client secret and device before issuing a key', async () => {
  const env = { APP_SECRET: appSecret, AUTH_TOKEN: 'test-server' } as Env;
  const headers = { 'X-App-Secret': appSecret };
  const forbidden = await worker.fetch(post('/auth?device_id=test'), env);
  const missing = await worker.fetch(post('/auth', headers), env);
  expect(forbidden.status).toBe(403);
  expect(missing.status).toBe(400);

  const response = await worker.fetch(
    post('/auth?device_id=test', headers),
    env
  );
  expect(response.status).toBe(200);
  expect(response.headers.get('Cache-Control')).toBe('no-store');
  const key = await response.text();
  expect(key).toBeTruthy();

  const otherDevice = post('/upload?device_id=other', {
    Authorization: 'Bearer ' + key,
  });
  expect((await worker.fetch(otherDevice, env)).status).toBe(401);
});
