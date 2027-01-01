/**
 * Welcome to Cloudflare Workers! This is your first worker.
 *
 * - Run `npm run dev` in your terminal to start a development server
 * - Open a browser tab at http://localhost:8787/ to see your worker in action
 * - Run `npm run deploy` to publish your worker
 *
 * Bind resources to your worker in `wrangler.jsonc`. After adding bindings, a type definition for the
 * `Env` object can be regenerated with `npm run cf-typegen`.
 *
 * Learn more at https://developers.cloudflare.com/workers/
 */

const corsHeaders = {
  'Access-Control-Allow-Origin': '*',
  'Access-Control-Allow-Methods': 'GET, POST, OPTIONS',
  'Access-Control-Allow-Headers': 'Content-Type, Authorization',
};

function errorResponse(status: number, message: string) {
  return new Response(message, { status, headers: corsHeaders });
}

/**
 * Generates a unique API key for a device using the server's master secret.
 */
async function generateDeviceKey(deviceId: string, secret: string | undefined) {
  if (!secret?.trim()) {
    return null;
  }

  const encoder = new TextEncoder();
  const data = encoder.encode(`${deviceId}:${secret}`);
  const hashBuffer = await crypto.subtle.digest('SHA-256', data);
  const hashArray = Array.from(new Uint8Array(hashBuffer));
  return hashArray.map((b) => b.toString(16).padStart(2, '0')).join('');
}

export default {
  async fetch(request: Request, env: Env): Promise<Response> {
    // Handle CORS preflight requests
    if (request.method === 'OPTIONS') {
      return new Response(null, { headers: corsHeaders });
    }

    const url = new URL(request.url);

    // Endpoint for the client to retrieve their specific API key
    if (url.pathname === '/auth' && request.method === 'POST') {
      // Check for a shared application secret to ensure the request is from the official app
      const appSecret = request.headers.get('X-App-Secret');
      if (!env.APP_SECRET || appSecret !== env.APP_SECRET) {
        return errorResponse(403, 'Forbidden');
      }

      const deviceId = url.searchParams.get('device_id');
      if (!deviceId) {
        return errorResponse(400, 'Missing device_id');
      }

      const key = await generateDeviceKey(deviceId, env.AUTH_TOKEN);
      if (!key) {
        return errorResponse(503, 'Service Unavailable');
      }
      return new Response(key, {
        headers: {
          ...corsHeaders,
          'Content-Type': 'text/plain',
          'Cache-Control': 'no-store',
        },
      });
    }

    // Route matching for the /upload path used in Tauri
    if (url.pathname === '/upload' && request.method === 'POST') {
      // 1. Extract metadata from query string
      const deviceId = url.searchParams.get('device_id');
      if (!deviceId) {
        return errorResponse(400, 'Missing device_id');
      }

      // 2. Validate Device-Specific Token
      const expectedKey = await generateDeviceKey(deviceId, env.AUTH_TOKEN);
      if (!expectedKey) {
        return errorResponse(503, 'Service Unavailable');
      }
      const auth = request.headers.get('Authorization');
      if (auth !== `Bearer ${expectedKey}`) {
        return errorResponse(401, 'Unauthorized');
      }

      // 3. Process the file (binary body) and store in R2
      const binaryData = await request.arrayBuffer().catch(() => null);
      if (!binaryData?.byteLength) {
        return new Response('Missing or unreadable artwork', {
          status: 400,
          headers: corsHeaders,
        });
      }
      const storageKey = `artworks/${deviceId}/albumart.png`;

      // Older clients label all covers as PNG, including UxPlay JPEGs.
      const bytes = new Uint8Array(binaryData);
      const jpeg = bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff;
      try {
        await env.BUCKET.put(storageKey, binaryData, {
          httpMetadata: { contentType: jpeg ? 'image/jpeg' : 'image/png' },
        });
      } catch {
        return new Response('Artwork storage unavailable', {
          status: 503,
          headers: corsHeaders,
        });
      }

      // 4. Return the public URL for the client to use
      const cdnUrl = `${env.R2_URL}/${storageKey}?t=${Date.now()}`;
      return new Response(cdnUrl, {
        headers: { ...corsHeaders, 'Content-Type': 'text/plain' },
      });
    }

    return errorResponse(404, 'Not Found');
  },
} satisfies ExportedHandler<Env>;
