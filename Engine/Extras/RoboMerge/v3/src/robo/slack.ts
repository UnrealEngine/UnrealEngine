// Copyright Epic Games, Inc. All Rights Reserved.

const { App } = require('@slack/bolt')
import { ContextualLogger } from "../common/logger"
import { DummySlackApp } from "../common/dummyslackserver"

interface SlackTokens {
	app: string
	bot: string
	user: string
	signature: string
}

export interface SlackMessageField {
	title: string
	value: string | number | boolean 
	short: boolean
}

// https://api.slack.com/docs/message-attachments#link_buttons
export interface SlackLinkButtonAction {
	type: "button"
	text: string
	url: string
	style?: "default" | "primary" | "danger" //black/white, (green), (red)
	value?: string
}

// https://api.slack.com/docs/interactive-message-field-guide#attachment_fields
export interface SlackAttachment {
	text?: string
	color?: string
	pretext?: string
	mrkdwn_in: string[] // ["pretext", "text", "fields"]
}

export interface SlackLinkButtonsAttachment extends SlackAttachment {
	text: string
	fallback: string
	actions: SlackLinkButtonAction[] // Up to 5 buttons can exist in one attachment before Slack gets mad
}

export enum SlackMessageStyles {
	GOOD = 'good',
	WARNING = 'warning',
	DANGER = 'danger'
}

export interface SlackMessage {
	text: string

	username?: string
	style?: SlackMessageStyles
	fields?: SlackMessageField[]
	title?: string
	title_link?: string
	icon_emoji?: string
	pretext?: string
	footer?: string

	// An array because the Slack API expects it to be
	attachments?: SlackAttachment[]
	// Direct Message support
	channel: string
	// Allows Markdown formatting in messages
	mrkdwn: boolean

	// For the dummy server implementation we store additional information
	cl?: number
	target?: string
}

export interface SlackFile {
	content: string
	channels: string
	filename?: string
	filetype?: string
	initial_comment?: string
	thread_ts?: string
	title?: string
}

const MAIN_MESSAGE_FIELDS = new Set(['username', 'icon_emoji', 'channel', 'target', 'cl'])

class SlackApp {
	readonly app: any

	constructor(readonly botToken: string, readonly userToken: string, appToken: string, signingSecret: string) {
        this.app = new App({
            token: botToken,
            appToken,
            signingSecret,
            socketMode: true,
          })
	}
}

export class Slack {

	// Assume a single slack connection for the time being, we can always rework this
	// similar to the PerforceContext to have different apps in the future if needed
	private static slackApp: SlackApp | DummySlackApp

	static async init(slackTokens?: SlackTokens) {
		if (slackTokens) {
			Slack.slackApp = new SlackApp(slackTokens.bot, slackTokens.user, slackTokens.app, slackTokens.signature)
			await Slack.slackApp.app.start()
		}
		else {
			// if we don't have slack toekns then create the dummy slack app instead
			Slack.slackApp = new DummySlackApp()
		}
	}

	constructor(private channel: string, private logger: ContextualLogger) {
	}

	async addUserToChannel(users: string, channel: string, externalUser?: boolean) {
		try {
			const slackApp = Slack.slackApp
			if (externalUser) {
				return await slackApp.app.client.admin.conversations.invite({token: slackApp.userToken || slackApp.botToken, channel_id: channel, user_ids: users})
			}
			
			return await slackApp.app.client.conversations.invite({token: slackApp.botToken, channel, users})
		}
		catch(error) {
			// addUserToChannel can be expected to fail and the caller will handle error codes
			return error.data
		}
	}

	async getChannelInfo(channel: string) {
		try {
			return (await Slack.slackApp.app.client.conversations.info({channel}))
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	async getPermalink(thread_ts: string, channel: string) {
		try {
			return (await Slack.slackApp.app.client.chat.getPermalink({
				channel,
				message_ts: thread_ts
			})).permalink
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	async postMessage(message: SlackMessage) {
		try {
			return (await Slack.slackApp.app.client.chat.postMessage(this.makeArgs(message))).ts
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	postMessageToDefaultChannel(message: SlackMessage) {
		message.channel = this.channel
		return this.postMessage(message)
	}

	async reply(thread_ts: string, message: SlackMessage) {
		try {
			const args = this.makeArgs(message)
			args.thread_ts = thread_ts
			return await Slack.slackApp.app.client.chat.postMessage(args)
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	async update(ts: string, message: SlackMessage) {
		try {
			const args = this.makeArgs(message)
			args.ts = ts
			return await Slack.slackApp.app.client.chat.update(args)
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	async uploadFile(file: SlackFile) {
		try {
			const result =  await Slack.slackApp.app.client.files.uploadV2({
				content: file.content,
				channel_id: file.channels,
				filename: file.filename,
				filetype: file.filetype,
				initial_comment: file.initial_comment,
				thread_ts: file.thread_ts,
				title: file.title
			})

			return (result.ok ? true : false)
		}
		catch(error) {
			this.logger.error(error)
			return false
		}
	}

	async lookupUserIdByEmail(email: string) {
		try {
			return (await Slack.slackApp.app.client.users.lookupByEmail({email})).user.id
		}
		catch(error) {
			this.logger.error(error)
			return {ok: false}
		}
	}

	async openDMConversation(users: string | string[]) {
		try {
			if (users instanceof Array) {
				users = users.join(',')
			}

			const result = await Slack.slackApp.app.client.conversations.open({users})
			return (result.ok && result.channel ? result.channel.id : null)
		}
		catch(error) {
			this.logger.error(error)
			return null
		}
	}

	private makeArgs(message: SlackMessage) {
		const args: {[arg: string]: any} = {}

		// markdown disabled to allow custom links
		// (seems can't have both a link and a user @ without looking up user ids)
		const attch: any = {color: message.style || 'good', text: message.text}
		args.attachments = [attch]

		// Add any explicit attachments
		if (message.attachments) {
			args.attachments = args.attachments.concat(message.attachments)
		}

		const opts = message as unknown as {[key: string]: any}
		for (const key in opts) {
			if (MAIN_MESSAGE_FIELDS.has(key)) {
				args[key] = opts[key]
			}
			else if (key !== 'style') {
				attch[key] = opts[key]
			}
		}

		// parse=client doesn't allow custom links (can't seem to specify it just for main message)
		// args.parse = 'client'
		// args.parse = 'full'
		args.link_names = 1

		// this is required for inclusivity
		args.text = message.text

		return args
	}
}