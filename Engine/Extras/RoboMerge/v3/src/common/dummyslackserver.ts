// Copyright Epic Games, Inc. All Rights Reserved.

import { setDefault } from './helper'

// This must be kept in sync with framework.ts
class DummyThread {
	CL: number
	target: string
	timestamp: number
	messages: string[] // the first message is the original post, the rest are replies
}

// The initial messages of any threads
// channel -> target -> messages for a change
const posted = new Map<string, Map<string, DummyThread[]>>()

// The contents of each thread
// channel -> timestamp -> messages
const threads = new Map<string, Map<number, DummyThread>>()

class DummySlackAdmin {
	static get conversations() {
		return DummySlackConversations
	}
}

class DummySlackAppInternal {

	static get client() {
		return DummySlackClient
	}
}

class DummySlackChat {

	static getPermalink(_: any) {
		return { ok: true }		
	}

	static postMessage(args: any) {
		if (args.thread_ts) {
			let dummyThread = threads.get(args.channel)?.get(args.thread_ts)!
			dummyThread.messages.push(args.attachments[0].text)
			return { ok: true }
		}
		else {
			let cl = args.cl
			let target = args.target
			if (cl && target) {

				const dummyThread = new DummyThread
				dummyThread.CL = cl
				dummyThread.target = target
				dummyThread.timestamp = Date.now()
				dummyThread.messages = [args.attachments[0].text]

				setDefault(
					setDefault(posted, args.channel, new Map),
					dummyThread.target, []
				).push(dummyThread)

				setDefault(threads, args.channel, new Map)
					.set(dummyThread.timestamp, dummyThread)

				return { ok: true, ts: dummyThread.timestamp }
			}
			else {
				console.log('dummy-slack POST: cl or edge not found', JSON.stringify(args))
				return { error: "cl or edge not found"}
			}
		}
	}

	static update(_: any) {
		return { ok: true }		
	}
}

class DummySlackClient {

	static get admin() {
		return DummySlackAdmin
	}

	static get chat() {
		return DummySlackChat
	}

	static get conversations() {
		return DummySlackConversations
	}

	static get files() {
		return DummySlackFiles
	}

	static get users() {
		return DummySlackUsers
	}

}

class DummySlackConversations {

	static invite(_: any) {
		return { ok: true }		
	}

	static open(args: any) {
		return { ok: true, channel: {id: args.users} }
	}

}

class DummySlackFiles {
	static uploadV2(_: any) {
		return { ok: true }		
	}
}

class DummySlackUsers {
	static lookupByEmail(args: any) {
		return { ok: true, user: { id: args.email } }
	}
}

export class DummySlackApp {

	get app() {
		return DummySlackAppInternal
	}

	get botToken() {
		return ""
	}

	get userToken() {
		return ""
	}

	static channelMessages(channel: string) {
		return [...(posted.get(channel) || [])]
	}
}