// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { compiler } from 'markdown-to-jsx';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it } from 'vitest';
import { escapeMarkdown, getJobStartedByMarkdown, getJobStartedByText } from 'horde/base/utilities/jobUtils';

const jane = { id: '65d4f282ff286703e0609c02', name: 'Jane Doe', email: 'jane.doe@example.com', login: 'jane.doe' };

// The name is whatever the service account's own token supplied. The login is what an administrator lists in a role.
const bot = { id: '65d4f282ff286703e0609c01', name: 'Jane Doe', email: '', login: 'corp:acme.build_bot_ci' };

// Renders text with the parser the Markdown component uses
const render = (markdown: string) => renderToStaticMarkup(compiler(markdown));

// Anything the parser makes of text other than text: formatting, a link, or a block
const blockOrFormatting = /<(em|strong|del|mark|code|pre|h[1-6]|ol|ul|li|table|a|img|p|div|br|hr|blockquote|sup|input)\b/;

// The text a reader sees in rendered HTML
const visibleText = (html: string) => html
   .replace(/<[^>]*>/g, '')
   .replace(/&lt;/g, '<')
   .replace(/&gt;/g, '>')
   .replace(/&quot;/g, '"')
   .replace(/&#x27;/g, "'")
   .replace(/&amp;/g, '&');

describe('getJobStartedByText', () => {

   it('names the scheduler for a job with no starting user', () => {
      expect(getJobStartedByText({})).toBe('scheduler');
   });

   it('names the user that started the job', () => {
      expect(getJobStartedByText({ startedByUserInfo: jane })).toBe('Jane Doe');
   });

   // The job page, the step page and the log header all read this, so a job that a service account started
   // for someone says so in each of them. The account is shown by its login: its name is its own choice, and
   // here it has chosen the name of the user
   it('adds the login of the service account that started the job on the user\'s behalf', () => {
      expect(getJobStartedByText({ startedByUserInfo: jane, startedViaUserInfo: bot })).toBe('Jane Doe via corp:acme.build_bot_ci');
   });

   it('falls back to the name of the service account when the server sends no login', () => {
      const { login, ...withoutLogin } = bot;
      expect(login).toBeDefined();
      expect(getJobStartedByText({ startedByUserInfo: jane, startedViaUserInfo: { ...withoutLogin, name: 'Build Bot' } })).toBe('Jane Doe via Build Bot');
   });

   // A response that was filtered down to the service account says nothing about who the job was started for
   it('does not show a service account without a user', () => {
      expect(getJobStartedByText({ startedViaUserInfo: bot })).toBe('scheduler');
      expect(getJobStartedByMarkdown({ startedViaUserInfo: bot })).toBe('scheduler');
   });
});

describe('escapeMarkdown', () => {

   // Unescaped, the parser reads punctuation in a name as formatting, and makes a link of a URL
   it('is needed: the Markdown parser reformats a name', () => {
      const html = render('Jane *Doe* <b>x</b> http://example.com');
      expect(html).toContain('<em>');
      expect(html).toContain('<b>');
      expect(html).toContain('<a ');
   });

   it('shows names and logins as written', () => {
      const values = [
         'corp:acme.build_bot_ci',
         'Jean-Luc O\'Brien (Contractor) Jr.',
         'a*b*c **d** __e__ ~~f~~',
         '`code` and \\ backslash',
         '# not a heading',
         '1. not a list',
         '- not a list',
         '| not | a | table |',
         'R&D <team> "quoted"',
         '{braces} [brackets] !bang +plus',
         'http://example.com/a_b and https://example.com',
         'a ==b== c and x=y',
         'a\\*b\\_c \\\\ d',
         'an entity as text: &lt;b&gt; &amp; &#x27;',
         '> not a quote',
         '--- and === and ***',
         '[^1]: not a footnote',
      ];
      for (const value of values) {
         const html = render(escapeMarkdown(value));
         expect(visibleText(html), value).toBe(value);
         expect(html, value).not.toMatch(blockOrFormatting);
      }
   });

   // A name is one line. Left alone, a line break starts a paragraph, a heading or a list, and those are not text
   it('puts a name that has line breaks or tabs on one line', () => {
      const cases: [string, string][] = [
         ['Jane\nDoe', 'Jane Doe'],
         ['Jane\r\n\r\nDoe', 'Jane Doe'],
         ['Jane\n===', 'Jane ==='],
         ['Jane  \nDoe', 'Jane   Doe'],
         ['Jane\n\n- Doe\n\n\tcode', 'Jane - Doe code'],
         ['Jane\u2028Doe', 'Jane Doe'],
      ];
      for (const [value, expected] of cases) {
         const html = render(escapeMarkdown(value));
         expect(visibleText(html), JSON.stringify(value)).toBe(expected);
         expect(html, JSON.stringify(value)).not.toMatch(blockOrFormatting);
      }
   });

   it('does not let a name carry a link, an image or HTML', () => {
      const html = render(escapeMarkdown('[click](http://example.com) ![x](http://example.com/x.png) <b onclick="x()">bold</b> <script>x()</script>'));
      expect(html).not.toMatch(/<(a|img|b|script)\b/);
      expect(html).not.toMatch(blockOrFormatting);
      expect(visibleText(html)).toBe('[click](http://example.com) ![x](http://example.com/x.png) <b onclick="x()">bold</b> <script>x()</script>');
   });
});

describe('getJobStartedByMarkdown', () => {

   it('gives text that renders as the plain description', () => {
      const job = { startedByUserInfo: { ...jane, name: 'Jean-Luc O\'Brien (Contractor)' }, startedViaUserInfo: bot };
      expect(visibleText(render(getJobStartedByMarkdown(job)))).toBe(getJobStartedByText(job));
      expect(getJobStartedByText(job)).toBe('Jean-Luc O\'Brien (Contractor) via corp:acme.build_bot_ci');
   });

   it('is unchanged for a name with nothing to escape', () => {
      expect(getJobStartedByMarkdown({ startedByUserInfo: jane })).toBe('Jane Doe');
   });
});
