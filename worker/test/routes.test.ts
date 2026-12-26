import { expect, it } from 'vitest';
import worker from '../src';

it('answers upload preflight before looking up credentials', async () => {
  const request = new Request('https://worker.test/upload', {
    method: 'OPTIONS',
  });
  const response = await worker.fetch(request, {} as Env);

  expect(response.status).toBe(200);
  expect(response.headers.get('Access-Control-Allow-Methods')).toContain(
    'POST'
  );
  expect(response.headers.get('Access-Control-Allow-Headers')).toContain(
    'Authorization'
  );
});

it('rejects unknown paths', async () => {
  const request = new Request('https://worker.test/not-a-route');
  const response = await worker.fetch(request, {} as Env);

  expect(response.status).toBe(404);
});
