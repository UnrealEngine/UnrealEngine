// Copyright Epic Games, Inc. All Rights Reserved.

import * as request from '../common/request'
import { SlackInteractivePayload } from './slack'
import { dispatchSlackInteractivePayload, extractHostFromSlackPayload, SlackDispatchContext } from './slack-actions'

const RECONNECT_DELAY_MS = 5000

// Slack requires view_submission ACK within 3 s. Keep our peer-forward deadline
// well under that so we still have time to post the envelope back.
const PEER_FORWARD_TIMEOUT_MS = 2500

export class SlackSocket {
	private ws: WebSocket | null = null
	private reconnectTimer: ReturnType<typeof setTimeout> | null = null
	private stopped = false

	constructor(
		private appToken: string,
		private externalUrl: string,
		private dispatchContext: SlackDispatchContext
	) {}

	async start() {
		this.stopped = false
		try {
			const wsUrl = await this.getWebSocketUrl()
			this.connect(wsUrl)
		}
		catch (err) {
			this.dispatchContext.logger.error(`Slack Socket Mode: failed to get WebSocket URL: ${err}`)
			this.scheduleReconnect()
		}
	}

	stop() {
		this.stopped = true
		if (this.reconnectTimer) {
			clearTimeout(this.reconnectTimer)
			this.reconnectTimer = null
		}
		this.ws?.close()
		this.ws = null
	}

	private async getWebSocketUrl(): Promise<string> {
		const resp = await fetch('https://slack.com/api/apps.connections.open', {
			method: 'POST',
			headers: {
				'Authorization': `Bearer ${this.appToken}`,
				'Content-Type': 'application/x-www-form-urlencoded'
			}
		})
		const json = await resp.json() as any
		if (!json.ok) {
			throw new Error(`apps.connections.open failed: ${json.error}`)
		}
		return json.url
	}

	private connect(url: string) {
		this.dispatchContext.logger.info('Slack Socket Mode: connecting...')
		const ws = new WebSocket(url)
		this.ws = ws

		ws.addEventListener('open', () => {
			this.dispatchContext.logger.info('Slack Socket Mode: connected')
		})

		ws.addEventListener('message', (event: MessageEvent) => {
			this.handleMessage(event.data as string)
		})

		ws.addEventListener('close', (event: Event) => {
			if (this.ws !== ws) return  // already replaced
			this.dispatchContext.logger.warn(`Slack Socket Mode: closed (code=${(event as any).code}), reconnecting...`)
			this.ws = null
			this.scheduleReconnect()
		})

		ws.addEventListener('error', () => {
			this.dispatchContext.logger.error('Slack Socket Mode: WebSocket error')
		})
	}

	private handleMessage(data: string) {
		let msg: any
		try {
			msg = JSON.parse(data)
		}
		catch {
			return
		}

		if (msg.type === 'hello') {
			this.dispatchContext.logger.verbose('Slack Socket Mode: hello received')
			return
		}

		if (msg.type === 'disconnect') {
			this.dispatchContext.logger.info('Slack Socket Mode: server requested disconnect, reconnecting...')
			this.ws?.close()
			return
		}

		if (msg.type === 'interactive') {
			const payload = msg.payload as SlackInteractivePayload
			if (payload?.type === 'view_submission') {
				// For view_submission, the response_action must be included in the envelope ACK.
				// Do NOT ACK immediately — wait for the dispatch result (within Slack's 3-second window).
				this.handleViewSubmission(msg.envelope_id, payload)
				return
			}
			// For block_actions, acknowledge immediately and handle asynchronously.
			if (msg.envelope_id) {
				this.ws?.send(JSON.stringify({ envelope_id: msg.envelope_id }))
			}
			this.handleInteractive(payload)
			return
		}

		// Acknowledge all other envelopes immediately
		if (msg.envelope_id) {
			this.ws?.send(JSON.stringify({ envelope_id: msg.envelope_id }))
		}
	}

	private handleInteractive(payload: SlackInteractivePayload) {
		if (!payload) return

		// Socket Mode load-balances events across connected instances — each payload
		// arrives at exactly one connection, chosen by Slack. If the button was posted
		// by a different instance we forward the payload to its /slack/forward endpoint
		// instead of dropping it. block_actions has already been ACKed to Slack, so
		// forwarding is fire-and-forget.
		const host = extractHostFromSlackPayload(payload)
		if (host && host !== this.externalUrl) {
			this.dispatchContext.logger.info(`Slack Socket Mode: forwarding block_action to peer '${host}'`)
			this.forwardToPeer(host, payload).catch(err => {
				this.dispatchContext.logger.error(`Slack Socket Mode: peer forward to '${host}' failed: ${err}`)
			})
			return
		}

		dispatchSlackInteractivePayload(payload, this.dispatchContext).catch(err => {
			this.dispatchContext.logger.error(`Slack Socket Mode: dispatch error: ${err}`)
		})
	}

	private async handleViewSubmission(envelopeId: string, payload: SlackInteractivePayload) {
		if (!payload) {
			if (envelopeId) this.ws?.send(JSON.stringify({ envelope_id: envelopeId }))
			return
		}

		// view_submission must include response_action in the envelope ACK within
		// Slack's 3 s window. On host mismatch, forward to the target peer, await its
		// response, and relay the response_action back to Slack.
		const host = extractHostFromSlackPayload(payload)
		if (host && host !== this.externalUrl) {
			this.dispatchContext.logger.info(`Slack Socket Mode: forwarding view_submission to peer '${host}'`)
			let ackPayload: any = {}
			try {
				const peerResp = await this.forwardToPeer(host, payload)
				if (peerResp?.response_action) {
					ackPayload.payload = peerResp
				}
			}
			catch (err) {
				this.dispatchContext.logger.error(`Slack Socket Mode: peer forward to '${host}' failed: ${err}`)
			}
			if (envelopeId) {
				this.ws?.send(JSON.stringify({ envelope_id: envelopeId, ...ackPayload }))
			}
			return
		}

		let ackPayload: any = {}
		try {
			const result = await dispatchSlackInteractivePayload(payload, this.dispatchContext)
			// Extract the response_action JSON from the result message and include it in the ACK
			if (result?.message && typeof result.message === 'string') {
				try {
					const parsed = JSON.parse(result.message)
					if (parsed?.response_action) {
						ackPayload.payload = parsed
					}
				}
				catch { /* message isn't JSON — no response_action to send */ }
			}
		}
		catch (err) {
			this.dispatchContext.logger.error(`Slack Socket Mode: view submission dispatch error: ${err}`)
		}

		if (envelopeId) {
			this.ws?.send(JSON.stringify({ envelope_id: envelopeId, ...ackPayload }))
		}
	}

	// POST the raw Slack payload to a peer instance's /slack/forward endpoint.
	// Bearer auth uses the shared app-level token — every peer sharing this Slack
	// app has the same token, so it's the natural trust boundary between them.
	// Returns the parsed response_action JSON (for view_submission) or undefined.
	private async forwardToPeer(host: string, payload: SlackInteractivePayload): Promise<any> {
		const url = host.replace(/\/+$/, '') + '/slack/forward'
		const body = JSON.stringify(payload)
		const postPromise = request.post({
			url,
			body,
			contentType: 'application/json',
			headers: { 'Authorization': `Bearer ${this.appToken}` }
		})
		const timeoutPromise = new Promise<string>((_done, fail) => {
			setTimeout(() => fail(new Error(`peer forward timed out after ${PEER_FORWARD_TIMEOUT_MS}ms`)), PEER_FORWARD_TIMEOUT_MS)
		})
		const respBody = await Promise.race([postPromise, timeoutPromise])
		if (!respBody) return undefined
		try {
			return JSON.parse(respBody)
		}
		catch {
			return undefined
		}
	}

	private scheduleReconnect() {
		if (this.stopped || this.reconnectTimer) return
		this.reconnectTimer = setTimeout(() => {
			this.reconnectTimer = null
			this.start()
		}, RECONNECT_DELAY_MS)
	}
}
