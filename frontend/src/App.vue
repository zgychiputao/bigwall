
<script setup>
import { ref, computed, onMounted, onUnmounted, watch } from 'vue'

const sessionKey = 'bigwall-auth-session'
const account = ref(null)
const authMode = ref('login')
const authUsername = ref('')
const authPassword = ref('')
const authError = ref('')
const authNotice = ref('')
const authBusy = ref(false)
const checkingSession = ref(true)
let session = null
let expiryTimer

const authErrors = {
  invalid_credentials: '用户名或密码错误。',
  invalid_credentials_payload: '账户服务拒绝了提交的数据，请刷新页面后重试。',
  username_taken: '这个用户名已被注册。',
}

async function authRequest(path, options = {}) {
  const { method = 'GET', credentials, token } = options
  const headers = {}
  if (credentials) headers['Content-Type'] = 'application/json'
  if (token) headers.Authorization = 'Bearer ' + token
  const response = await fetch('/api/auth/' + path, {
    method,
    headers,
    body: credentials ? JSON.stringify(credentials) : undefined,
  })
  if (response.status === 204) return
  const data = await response.json().catch(() => null)
  if (!response.ok) {
    const error = new Error(authErrors[data?.error] || '账户服务暂时不可用，请稍后重试。')
    error.status = response.status
    throw error
  }
  if (!data?.user) throw new Error('账户服务返回了无效响应。')
  return data
}

function clearSession() {
  window.clearTimeout(expiryTimer)
  account.value = null
  session = null
  try {
    sessionStorage.removeItem(sessionKey)
  } catch {
    // The browser may have disabled storage.
  }
}

function useSession(user, currentSession) {
  session = currentSession
  account.value = user
  window.clearTimeout(expiryTimer)
  expiryTimer = window.setTimeout(() => {
    clearSession()
    authNotice.value = '登录已过期，请重新登录。'
  }, Math.max(0, currentSession.expiresAt - Date.now()))
}

onMounted(async () => {
  try {
    let saved
    try {
      saved = JSON.parse(sessionStorage.getItem(sessionKey) || 'null')
    } catch {
      clearSession()
    }
    if (!saved) return
    if (typeof saved.token !== 'string' || !Number.isFinite(saved.expiresAt) ||
        saved.expiresAt <= Date.now()) {
      clearSession()
      return
    }
    const { user } = await authRequest('me', { token: saved.token })
    useSession(user, saved)
  } catch (error) {
    if (error.status === 401) {
      clearSession()
      authNotice.value = '登录已过期，请重新登录。'
    } else {
      authError.value = '无法验证登录状态，请确认后端服务已启动。'
    }
  } finally {
    checkingSession.value = false
  }
})

onUnmounted(() => window.clearTimeout(expiryTimer))

function switchAuthMode() {
  authMode.value = authMode.value === 'login' ? 'register' : 'login'
  authPassword.value = ''
  authError.value = ''
  authNotice.value = ''
}

async function submitAuth() {
  if (authBusy.value) return
  authError.value = ''
  authNotice.value = ''
  const mode = authMode.value
  const username = authUsername.value.trim()
  const password = authPassword.value
  const encoder = new TextEncoder()
  const passwordBytes = encoder.encode(password).length
  if (mode === 'register' && !/^[A-Za-z0-9_-]{3,32}$/.test(username)) {
    authError.value = '用户名需为 3～32 位，只能使用英文字母、数字、下划线或连字符，例如 student_01。'
    return
  }
  if (!username || encoder.encode(username).length > 128 || username.includes('\0')) {
    authError.value = '请输入注册时使用的用户名。'
    return
  }
  if (mode === 'register' && passwordBytes < 8) {
    authError.value = `密码至少需要 8 个 UTF-8 字节，当前为 ${passwordBytes} 个字节。`
    return
  }
  if (passwordBytes > 128) {
    authError.value = `密码最多允许 128 个 UTF-8 字节，当前为 ${passwordBytes} 个字节。`
    return
  }
  authBusy.value = true
  try {
    const data = await authRequest(mode, {
      method: 'POST',
      credentials: { username, password },
    })
    authPassword.value = ''
    if (mode === 'register') {
      authMode.value = 'login'
      authNotice.value = '注册成功，请登录。'
      return
    }
    if (typeof data.token !== 'string' || !Number.isFinite(data.expires_in) || data.expires_in <= 0) {
      throw new Error('账户服务返回了无效会话。')
    }
    const nextSession = { token: data.token, expiresAt: Date.now() + data.expires_in * 1000 }
    try {
      sessionStorage.setItem(sessionKey, JSON.stringify(nextSession))
    } catch {
      // Keep the session in memory when storage is unavailable.
    }
    selectSection('队友招募')
    myTab.value = 'account'
    useSession(data.user, nextSession)
  } catch (error) {
    authError.value = error instanceof TypeError ? '无法连接后端，请确认服务已启动。' : error.message
  } finally {
    authBusy.value = false
  }
}

async function signOut() {
  if (authBusy.value || !session) return
  authBusy.value = true
  authError.value = ''
  try {
    await authRequest('logout', { method: 'POST', token: session.token })
    clearSession()
  } catch (error) {
    if (error.status === 401) clearSession()
    else authError.value = '退出失败，请检查后端连接后重试。'
  } finally {
    authBusy.value = false
  }
}

// ========================
// 1. 左侧导航
// ========================

const sections = [
  '队友招募',
  '意见反馈',
  '招新信息',
  '摸鱼妙招',
  '我的'
]

const activeSection = ref('队友招募')

// 队友招募页面：home / publish / browse
const page = ref('home')

// 个人中心页面
const myTab = ref('account')

// ========================
// 2. 本地数据存储
// ========================

function loadArray(key) {
  try {
    const value = JSON.parse(
      localStorage.getItem(key) || '[]'
    )
    return Array.isArray(value) ? value : []
  } catch {
    return []
  }
}

function loadObject(key) {
  try {
    const value = JSON.parse(
      localStorage.getItem(key) || '{}'
    )
    return value &&
      typeof value === 'object' &&
      !Array.isArray(value)
      ? value
      : {}
  } catch {
    return {}
  }
}

function saveData(key, value) {
  try {
    localStorage.setItem(key, JSON.stringify(value))
    return true
  } catch {
    return false
  }
}

// ========================
// 3. 全局消息
// ========================

const message = ref('')
const messageType = ref('success')

function notify(text, type = 'success') {
  message.value = text
  messageType.value = type
}

function clearMessage() {
  message.value = ''
}

function selectSection(section) {
  activeSection.value = section
  page.value = 'home'
  clearMessage()
}

function navigate(target) {
  page.value = target
  clearMessage()
  if (target === 'browse' || target === 'publish') refreshPosts()
}

// ========================
// 4. 赛事分类
// ========================

const competitions = ref([
  '数学建模（国赛）'
])

const selectedCompetition = ref('数学建模（国赛）')

const showCustom = ref(false)
const customName = ref('')
const publishingCompetition = computed(() =>
  showCustom.value ? customName.value.trim() : selectedCompetition.value
)

function selectCompetition(name) {
  selectedCompetition.value = name
  showCustom.value = false
  clearMessage()
}

// ========================
// 5. 招募信息发布
// ========================

// team = 找队伍
// member = 找队员
const mode = ref('team')

const title = ref('')
const introduction = ref('')
const expectation = ref('')
const contactAllowed = ref(false)

const posts = ref([])
const postsLoading = ref(false)
const postsError = ref('')
const postSaving = ref(false)
let postsRequest = 0

async function recruitmentRequest(path = '', method = 'GET', payload) {
  const activeSession = session
  const headers = { Authorization: 'Bearer ' + activeSession.token }
  if (payload) headers['Content-Type'] = 'application/json'
  const response = await fetch('/api/recruitment/posts' + path, {
    method,
    headers,
    body: payload ? JSON.stringify(payload) : undefined,
  })
  if (session !== activeSession) return
  if (response.status === 401) {
    clearSession()
    authNotice.value = '登录已过期，请重新登录。'
    return
  }
  if (!response.ok) {
    throw new Error(response.status === 400
      ? '请检查招募内容和赛事选项。'
      : '操作失败，请检查后端连接后重试。')
  }
  if (response.status === 204) return true
  return response.json()
}

async function refreshPosts() {
  if (!session) return
  const request = ++postsRequest
  postsLoading.value = true
  postsError.value = ''
  try {
    const data = await recruitmentRequest()
    if (!data || request !== postsRequest) return
    if (!Array.isArray(data.posts)) throw new Error('招募列表格式无效。')
    posts.value = data.posts
    if (Array.isArray(data.competitions)) competitions.value = data.competitions
  } catch {
    if (request === postsRequest) postsError.value = '无法加载招募信息，请确认后端已启动后重试。'
  } finally {
    if (request === postsRequest) postsLoading.value = false
  }
}

watch(account, user => {
  postsRequest++
  posts.value = []
  postsError.value = ''
  postsLoading.value = false
  postSaving.value = false
  if (user) refreshPosts()
})

const isTeam = computed(() => mode.value === 'team')

function switchMode(nextMode) {
  mode.value = nextMode
  clearMessage()
}

async function publish() {
  if (!session || postSaving.value) return
  const activeSession = session
  const post = {
    type: mode.value,
    competition: publishingCompetition.value,
    title: title.value.trim(),
    introduction: introduction.value.trim(),
    expectation: expectation.value.trim(),
    contactAllowed: contactAllowed.value,
  }

  if (!post.competition) {
    notify('请输入赛事名称', 'error')
    return
  }

  if (!post.title || !post.introduction || !post.expectation) {
    notify('请填写完整的招募信息', 'error')
    return
  }

  postSaving.value = true
  try {
    const result = await recruitmentRequest('', 'POST', post)
    if (!result || session !== activeSession) return
    if (title.value.trim() === post.title) title.value = ''
    if (introduction.value.trim() === post.introduction) introduction.value = ''
    if (expectation.value.trim() === post.expectation) expectation.value = ''
    if (contactAllowed.value === post.contactAllowed) contactAllowed.value = false
    if (showCustom.value && customName.value.trim() === post.competition) {
      customName.value = ''
      showCustom.value = false
    }
    notify('提交成功！当前状态：待人工审核')
    await refreshPosts()
  } catch (error) {
    if (session === activeSession) notify(error.message || '提交失败，请重试。', 'error')
  } finally {
    if (session === activeSession) postSaving.value = false
  }
}

// ========================
// 6. 招募信息浏览
// ========================

// players = 队友浏览
// teams = 队伍浏览
const browseMode = ref('players')

const approvedPosts = computed(() => {
  const targetType = browseMode.value === 'players'
    ? 'team'
    : 'member'

  return posts.value.filter(post =>
    post.competition === selectedCompetition.value &&
    post.type === targetType &&
    post.status === 'approved'
  )
})

// ========================
// 7. 我的：账户信息
// ========================

const savedProfile = loadObject('bigwall-profile')

const profile = ref({
  nickname: savedProfile.nickname || 'BigWall 用户',
  bio: savedProfile.bio || ''
})

function saveProfile() {
  const nickname = profile.value.nickname.trim()

  if (!nickname) {
    notify('昵称不能为空', 'error')
    return
  }

  const updated = {
    nickname,
    bio: profile.value.bio.trim()
  }

  if (saveData('bigwall-profile', updated)) {
    profile.value = updated
    notify('账户信息保存成功')
  } else {
    notify('账户信息保存失败', 'error')
  }
}

// ========================
// 8. 我的：收到的联系
// ========================

const contacts = ref(loadArray('bigwall-contacts'))

// 当前版本仅展示本地保存的联系记录。
// 真实联系功能需要后端、身份认证和权限校验。

// ========================
// 9. 我的：发布管理
// ========================

const myPosts = computed(() => posts.value.filter(post => post.mine))

function getStatusText(status) {
  if (status === 'approved') return '审核通过'
  if (status === 'rejected') return '审核未通过'
  return '待审核'
}

function formatDate(date) {
  if (!date) return '未知时间'

  const parsed = new Date(date)
  if (Number.isNaN(parsed.getTime())) return '未知时间'

  return parsed.toLocaleString('zh-CN')
}

async function deletePost(id) {
  if (!session || postSaving.value || !window.confirm('确定要永久删除这条招募信息吗？')) return
  const activeSession = session
  postSaving.value = true
  try {
    const result = await recruitmentRequest('/' + encodeURIComponent(id), 'DELETE')
    if (!result || session !== activeSession) return
    posts.value = posts.value.filter(post => post.id !== id)
    notify('招募信息已删除')
    await refreshPosts()
  } catch (error) {
    if (session === activeSession) notify(error.message || '删除失败，请重试。', 'error')
  } finally {
    if (session === activeSession) postSaving.value = false
  }
}
</script>

<template>
  <main v-if="!account" class="auth-screen">
    <section class="auth-card">
      <h1>BigWall 大墙</h1>
      <p v-if="checkingSession" role="status">正在检查登录状态…</p>
      <form v-else @submit.prevent="submitAuth">
        <h2>{{ authMode === 'login' ? '登录后使用校园墙' : '注册账户' }}</h2>
        <label for="auth-username">用户名</label>
        <input id="auth-username" v-model="authUsername" autocomplete="username" required
          :maxlength="authMode === 'register' ? 32 : 128"
          :disabled="authBusy" />
        <label for="auth-password">密码</label>
        <input id="auth-password" v-model="authPassword" type="password" required
          :autocomplete="authMode === 'login' ? 'current-password' : 'new-password'"
          maxlength="128" :disabled="authBusy" />
        <p v-if="authMode === 'register'">用户名限 3 至 32 个英文字母、数字、下划线或连字符。</p>
        <p v-if="authMode === 'register'">密码需为 8～128 个 UTF-8 字节。</p>
        <p v-if="authError" role="alert">{{ authError }}</p>
        <p v-if="authNotice" role="status">{{ authNotice }}</p>
        <button type="submit" class="primary-btn" :disabled="authBusy">
          {{ authMode === 'login' ? '登录' : '注册' }}
        </button>
        <button type="button" class="auth-switch" :disabled="authBusy" @click="switchAuthMode">
          {{ authMode === 'login' ? '创建账户' : '返回登录' }}
        </button>
      </form>
    </section>
  </main>
  <div v-else class="app">

    <!-- 顶部导航 -->
    <header class="header">
      <div class="logo" @click="selectSection('队友招募')">
        BigWall <span>大墙</span>
      </div>

      <div class="header-right">
        <span class="site-description">校园队友招募社区</span>

        <button
          class="user-shortcut"
          @click="selectSection('我的')"
        >
          {{ profile.nickname }}
        </button>
      </div>
    </header>

    <div class="workspace">

      <!-- 左侧功能区 -->
      <aside class="sidebar">
        <h3>功能区</h3>

        <button
          v-for="section in sections"
          :key="section"
          :class="{ active: activeSection === section }"
          @click="selectSection(section)"
        >
          {{ section }}
        </button>
      </aside>

      <!-- 页面主体 -->
      <main class="main">
        <div v-if="(activeSection === '队友招募' && page === 'browse') ||
          (activeSection === '我的' && myTab === 'posts')">
          <p v-if="postsLoading" role="status">正在加载招募信息…</p>
          <div v-if="postsError" role="alert">
            {{ postsError }}
            <button type="button" @click="refreshPosts">重试</button>
          </div>
        </div>

        <!-- ===================== -->
        <!-- 队友招募 -->
        <!-- ===================== -->

        <template v-if="activeSection === '队友招募'">

          <!-- 招募首页 -->
          <section v-if="page === 'home'" class="home">
            <h1>队友招募</h1>
            <p>寻找志同道合的伙伴，一起完成目标</p>

            <div class="entry-grid">

              <button
                class="entry-card"
                @click="navigate('publish')"
              >
                <span class="entry-icon">✎</span>
                <strong>信息发布</strong>
                <small>发布个人求队或团队招募信息</small>
              </button>

              <button
                class="entry-card"
                @click="navigate('browse')"
              >
                <span class="entry-icon">⌕</span>
                <strong>信息浏览</strong>
                <small>寻找合适的队友或队伍</small>
              </button>

            </div>
          </section>

          <!-- 发布与浏览 -->
          <template v-else>

            <div class="page-top">
              <button class="back" @click="navigate('home')">
                ← 返回队友招募
              </button>
              <h2>
                {{ page === 'publish' ? '信息发布' : '信息浏览' }}
              </h2>
            </div>

            <div class="inner-layout">

              <!-- 赛事类型 -->
              <aside class="competition-sidebar">
                <h3>赛事类型</h3>

                <button
                  v-for="item in competitions"
                  :key="item"
                  :class="{
                    active: selectedCompetition === item && (page !== 'publish' || !showCustom)
                  }"
                  @click="selectCompetition(item)"
                >
                  {{ item }}
                </button>

                <button
                  v-if="page === 'publish'"
                  class="custom-btn"
                  @click="showCustom = !showCustom"
                >
                  + 自定义赛事
                </button>

                <div v-if="page === 'publish' && showCustom" class="custom-form">
                  <input
                    v-model="customName"
                    maxlength="100"
                    aria-label="自定义赛事名称"
                    placeholder="输入赛事名称"
                  />

                  <p class="hint">
                    填完招募信息后，赛事和帖子会一起提交审核。
                  </p>
                </div>
              </aside>

              <div class="content">

                <!-- 信息发布 -->
                <template v-if="page === 'publish'">

                  <div class="tabs">
                    <button
                      :class="{ selected: isTeam }"
                      @click="switchMode('team')"
                    >
                      找队伍
                    </button>

                    <button
                      :class="{ selected: !isTeam }"
                      @click="switchMode('member')"
                    >
                      找队员
                    </button>
                  </div>

                  <div class="panel">
                    <h2>
                      {{ isTeam ? '寻找队伍' : '招募队员' }}
                    </h2>

                    <p class="subtitle">
                      {{ publishingCompetition || '请填写赛事名称' }}
                    </p>

                    <label>招募标题</label>
                    <input
                      v-model="title"
                      maxlength="100"
                      placeholder="请输入招募标题"
                    />

                    <label>
                      {{ isTeam ? '个人简介' : '团队简介' }}
                    </label>

                    <textarea
                      v-model="introduction"
                      maxlength="3000"
                      rows="5"
                      :placeholder="isTeam
                        ? '描述你的专业、技能、竞赛经历等，注意保护隐私'
                        : '描述团队成员情况、已有能力及参赛目标'"
                    ></textarea>

                    <label>
                      {{
                        isTeam
                          ? '期待队伍情况、参赛意愿及投入时间'
                          : '期待队员情况、能力要求及投入时间'
                      }}
                    </label>

                    <textarea
                      v-model="expectation"
                      maxlength="3000"
                      rows="5"
                      :placeholder="isTeam
                        ? '描述你希望加入怎样的队伍，以及可投入的时间'
                        : '描述希望招募怎样的队员，以及所需投入的时间'"
                    ></textarea>

                    <div class="privacy">
                      <div>
                        <strong>允许通过大墙联系你</strong>
                        <p>
                          允许其他用户通过平台向你发起联系
                        </p>
                      </div>

                      <input
                        v-model="contactAllowed"
                        type="checkbox"
                        aria-label="允许通过大墙联系"
                      />
                    </div>

                    <p class="review-notice">
                      发布内容需要经过人工审核，
                      审核通过后才会公开展示。
                    </p>

                    <button
                      class="primary-btn"
                      :disabled="postSaving"
                      @click="publish"
                    >
                      提交人工审核
                    </button>
                  </div>

                </template>

                <!-- 信息浏览 -->
                <template v-else-if="page === 'browse'">

                  <div class="tabs">
                    <button
                      :class="{
                        selected: browseMode === 'players'
                      }"
                      @click="browseMode = 'players'"
                    >
                      队友浏览
                    </button>

                    <button
                      :class="{
                        selected: browseMode === 'teams'
                      }"
                      @click="browseMode = 'teams'"
                    >
                      队伍浏览
                    </button>
                  </div>

                  <div class="panel">
                    <h2>
                      {{
                        browseMode === 'players'
                          ? '寻找合适的队友'
                          : '寻找合适的队伍'
                      }}
                    </h2>

                    <p class="subtitle">
                      {{ selectedCompetition }} · 已审核信息
                    </p>

                    <div
                      v-if="!postsLoading && !postsError && approvedPosts.length === 0"
                      class="empty"
                    >
                      暂无审核通过的招募信息
                    </div>

                    <div
                      v-for="post in approvedPosts"
                      :key="post.id"
                      class="post-card"
                    >
                      <h3>{{ post.title }}</h3>

                      <p class="post-content">
                        {{ post.introduction }}
                      </p>

                      <p class="post-content">
                        <strong>招募期望：</strong>
                        {{ post.expectation }}
                      </p>

                      <small>
                        {{
                          post.contactAllowed
                            ? '允许平台内联系'
                            : '暂不接受联系'
                        }}
                      </small>
                    </div>
                  </div>

                </template>

              </div>
            </div>
          </template>

        </template>

        <!-- ===================== -->
        <!-- 我的 -->
        <!-- ===================== -->

        <template v-else-if="activeSection === '我的'">

          <section class="my-page">
            <h1>个人中心</h1>

            <p class="subtitle">
              管理账户信息、联系消息及我的发布
            </p>

            <div class="my-tabs">

              <button
                :class="{ selected: myTab === 'account' }"
                @click="myTab = 'account'; clearMessage()"
              >
                账户信息
              </button>

              <button
                :class="{ selected: myTab === 'contacts' }"
                @click="myTab = 'contacts'; clearMessage()"
              >
                收到的联系
              </button>

              <button
                :class="{ selected: myTab === 'posts' }"
                @click="myTab = 'posts'; clearMessage(); refreshPosts()"
              >
                我的发布（{{ myPosts.length }}）
              </button>

            </div>

            <!-- 账户信息 -->
            <div v-if="myTab === 'account'" class="my-panel">

              <h2>账户信息</h2>
              <p>登录账户：{{ account.username }}</p>
              <button type="button" class="primary-btn" :disabled="authBusy" @click="signOut">
                退出登录
              </button>
              <p v-if="authError" role="alert">{{ authError }}</p>

              <label>用户昵称</label>

              <input
                v-model="profile.nickname"
                maxlength="30"
                placeholder="请输入用户昵称"
              />

              <label>个人简介</label>

              <textarea
                v-model="profile.bio"
                maxlength="500"
                rows="5"
                placeholder="介绍自己的专业、兴趣和技能"
              ></textarea>

              <button
                class="primary-btn save-profile-btn"
                @click="saveProfile"
              >
                保存账户信息
              </button>

              <p class="hint">
                昵称和个人简介保存在当前浏览器。
              </p>

            </div>

            <!-- 收到的联系 -->
            <div v-else-if="myTab === 'contacts'" class="my-panel">

              <h2>收到的联系</h2>

              <div v-if="contacts.length === 0" class="empty">
                暂无收到的联系
              </div>

              <div
                v-for="contact in contacts"
                :key="contact.id"
                class="my-post"
              >
                <h3>
                  {{ contact.senderName || '其他用户' }}
                </h3>

                <p class="post-content">
                  {{ contact.content }}
                </p>

                <small>
                  {{ formatDate(contact.createdAt) }}
                </small>
              </div>

              <p class="hint">
                真实的站内联系功能需要接入后端用户系统。
              </p>

            </div>

            <!-- 我的发布 -->
            <div v-else class="my-panel">

              <h2>我的发布</h2>

              <p class="subtitle">
                查看审核状态，管理已经提交的招募信息
              </p>

              <div v-if="!postsLoading && !postsError && myPosts.length === 0" class="empty">
                你还没有发布过招募信息
              </div>

              <div
                v-for="post in myPosts"
                :key="post.id"
                class="my-post"
              >

                <div class="my-post-header">
                  <h3>{{ post.title }}</h3>

                  <span
                    class="status"
                    :class="post.status || 'pending'"
                  >
                    {{ getStatusText(post.status) }}
                  </span>
                </div>

                <p class="subtitle">
                  {{ post.competition }}
                  ·
                  {{
                    post.type === 'team'
                      ? '找队伍'
                      : '找队员'
                  }}
                </p>

                <div class="post-details">

                  <strong>
                    {{
                      post.type === 'team'
                        ? '个人简介'
                        : '团队简介'
                    }}
                  </strong>

                  <p class="post-content">
                    {{ post.introduction }}
                  </p>

                  <strong>招募期望</strong>

                  <p class="post-content">
                    {{ post.expectation }}
                  </p>

                  <p class="contact-status">
                    联系状态：
                    {{
                      post.contactAllowed
                        ? '允许其他用户联系'
                        : '不允许其他用户联系'
                    }}
                  </p>
                </div>

                <div class="my-post-footer">

                  <small>
                    发布于
                    {{ formatDate(post.createdAt) }}
                  </small>

                  <button
                    class="delete-btn"
                    :disabled="postSaving"
                    @click="deletePost(post.id)"
                  >
                    删除信息
                  </button>

                </div>
              </div>
            </div>
          </section>

        </template>

        <!-- 其他栏目 -->
        <div v-else class="placeholder">
          <h2>{{ activeSection }}</h2>
          <p>该功能将在后续版本中开发。</p>
        </div>

        <!-- 全局消息 -->
        <div
          v-if="message"
          class="toast"
          :class="{ error: messageType === 'error' }"
          role="status"
        >
          {{ message }}
          <button
            class="toast-close"
            aria-label="关闭提示"
            @click="clearMessage"
          >
            ×
          </button>
        </div>

      </main>
    </div>
  </div>
</template>

<style scoped>
.auth-screen {
  display: grid;
  min-height: 100vh;
  place-items: center;
  padding: 24px;
  background: #f4f6fa;
  color: #18253a;
}

.auth-card {
  width: min(100%, 420px);
  padding: 32px;
  border-radius: 16px;
  background: #fff;
  box-shadow: 0 12px 36px #18253a18;
}

.auth-card form {
  display: grid;
  gap: 12px;
  margin-top: 16px;
}

.auth-card input {
  width: 100%;
  padding: 10px 12px;
  border: 1px solid #8c9ab0;
  border-radius: 6px;
  font: inherit;
}

.auth-switch {
  border: 0;
  background: none;
  color: #2454aa;
  cursor: pointer;
}

.auth-card [role="alert"] {
  color: #a62323;
}

/* ========================
   基础样式
======================== */

* {
  box-sizing: border-box;
}

.app {
  min-height: 100vh;
  width: 100%;
  background: #f5f7fb;
  color: #1f2937;
  font-family: Arial, "Microsoft YaHei", sans-serif;
}

button,
input,
textarea {
  font: inherit;
}

button {
  cursor: pointer;
}

button:disabled {
  cursor: not-allowed;
}

/* ========================
   顶部导航
======================== */

.header {
  height: 76px;
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 20px;
  padding: 0 36px;
  background: white;
  border-bottom: 1px solid #e5e7eb;
}

.logo {
  font-size: 30px;
  font-weight: 800;
  color: #2563eb;
  cursor: pointer;
  white-space: nowrap;
}

.logo span {
  font-size: 17px;
  color: #374151;
}

.header-right {
  display: flex;
  align-items: center;
  gap: 24px;
}

.site-description {
  color: #6b7280;
}

.user-shortcut {
  padding: 10px 16px;
  border: 1px solid #dbeafe;
  border-radius: 20px;
  background: #eff6ff;
  color: #2563eb;
}

/* ========================
   页面主体布局
======================== */

.workspace {
  display: grid;
  grid-template-columns: 220px minmax(0, 1fr);
  width: 100%;
  min-height: calc(100vh - 76px);
}

.sidebar {
  padding: 25px 16px;
  background: white;
  border-right: 1px solid #e5e7eb;
}

.sidebar h3,
.competition-sidebar h3 {
  padding: 0 12px;
  font-size: 15px;
  color: #6b7280;
}

.sidebar button,
.competition-sidebar > button {
  display: block;
  width: 100%;
  padding: 15px;
  margin: 8px 0;
  border: none;
  border-radius: 9px;
  background: transparent;
  color: #374151;
  text-align: left;
}

.sidebar button:hover,
.competition-sidebar > button:hover {
  background: #f3f4f6;
}

.sidebar button.active,
.competition-sidebar > button.active {
  background: #eff6ff;
  color: #2563eb;
  font-weight: 700;
}

.main {
  min-width: 0;
  width: 100%;
}

/* ========================
   队友招募入口
======================== */

.home {
  max-width: 1100px;
  margin: 90px auto 0;
  padding: 24px;
  text-align: center;
}

.home h1 {
  font-size: 36px;
}

.home > p {
  color: #6b7280;
}

.entry-grid {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 35px;
  margin-top: 60px;
}

.entry-card {
  display: flex;
  min-height: 240px;
  flex-direction: column;
  align-items: center;
  justify-content: center;
  gap: 20px;
  padding: 24px;
  background: white;
  border: 1px solid #e5e7eb;
  border-radius: 16px;
  color: #1f2937;
  transition: 0.2s;
}

.entry-card:hover {
  border-color: #2563eb;
  box-shadow: 0 8px 24px #2563eb15;
  transform: translateY(-3px);
}

.entry-card strong {
  font-size: 26px;
}

.entry-card small {
  color: #6b7280;
}

.entry-icon {
  font-size: 38px;
  color: #2563eb;
}

/* ========================
   发布和浏览布局
======================== */

.page-top {
  padding: 25px 32px;
  background: white;
  border-bottom: 1px solid #e5e7eb;
}

.page-top h2 {
  margin: 12px 0 0;
}

.back {
  padding: 0;
  border: none;
  background: transparent;
  color: #2563eb;
}

.inner-layout {
  display: grid;
  grid-template-columns: 240px minmax(0, 1fr);
  min-height: calc(100vh - 170px);
}

.competition-sidebar {
  padding: 22px 14px;
  background: white;
  border-right: 1px solid #e5e7eb;
}

.competition-sidebar .custom-btn {
  color: #2563eb;
}

.custom-form {
  padding: 10px;
}

.custom-form input {
  width: 100%;
  padding: 10px;
  border: 1px solid #d1d5db;
  border-radius: 8px;
}

.content {
  min-width: 0;
  width: 100%;
  padding: 32px;
}

.tabs {
  display: flex;
  gap: 14px;
  max-width: 900px;
  margin: 0 auto 24px;
}

.tabs button {
  flex: 1;
  padding: 18px;
  background: white;
  border: 1px solid #e5e7eb;
  border-radius: 10px;
  font-size: 17px;
}

.tabs button.selected {
  color: #2563eb;
  border-color: #2563eb;
  background: #eff6ff;
  font-weight: bold;
}

.panel {
  width: 100%;
  max-width: 900px;
  padding: 32px;
  margin: auto;
  background: white;
  border: 1px solid #e5e7eb;
  border-radius: 14px;
}

.panel h2 {
  margin: 0;
}

.subtitle {
  color: #6b7280;
  line-height: 1.6;
}

.panel label {
  display: block;
  margin: 24px 0 10px;
  font-weight: 600;
}

.panel input:not([type="checkbox"]),
.panel textarea {
  display: block;
  width: 100%;
  padding: 14px;
  border: 1px solid #d1d5db;
  border-radius: 8px;
}

.panel textarea {
  resize: vertical;
  line-height: 1.7;
}

.privacy {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 20px;
  margin: 26px 0;
  padding: 18px 0;
  border-top: 1px solid #e5e7eb;
}

.privacy p {
  font-size: 13px;
  color: #6b7280;
}

.privacy input {
  width: 20px;
  height: 20px;
  flex-shrink: 0;
}

.review-notice {
  color: #6b7280;
  font-size: 13px;
  line-height: 1.6;
}

.primary-btn {
  width: 100%;
  padding: 16px;
  border: none;
  border-radius: 9px;
  background: #2563eb;
  color: white;
  font-weight: 600;
}

.primary-btn:hover {
  background: #1d4ed8;
}

/* ========================
   浏览列表
======================== */

.empty {
  padding: 80px 20px;
  text-align: center;
  color: #9ca3af;
}

.post-card {
  padding: 20px;
  margin-top: 16px;
  border: 1px solid #e5e7eb;
  border-radius: 10px;
}

.post-card h3 {
  margin: 0 0 14px;
}

.post-card small {
  color: #6b7280;
}

.post-content {
  white-space: pre-wrap;
  overflow-wrap: anywhere;
  line-height: 1.7;
}

/* ========================
   我的：个人中心
======================== */

.my-page {
  max-width: 1100px;
  margin: 0 auto;
  padding: 36px;
}

.my-page h1 {
  margin: 0 0 8px;
  font-size: 32px;
}

.my-tabs {
  display: flex;
  flex-wrap: wrap;
  gap: 12px;
  margin: 30px 0 24px;
}

.my-tabs button {
  padding: 14px 26px;
  border: 1px solid #e5e7eb;
  border-radius: 10px;
  background: white;
  color: #374151;
}

.my-tabs button.selected {
  background: #eff6ff;
  border-color: #2563eb;
  color: #2563eb;
  font-weight: bold;
}

.my-panel {
  padding: 30px;
  background: white;
  border: 1px solid #e5e7eb;
  border-radius: 14px;
}

.my-panel h2 {
  margin-top: 0;
}

.my-panel label {
  display: block;
  margin: 24px 0 10px;
  font-weight: 600;
}

.my-panel input,
.my-panel textarea {
  display: block;
  width: 100%;
  padding: 14px;
  border: 1px solid #d1d5db;
  border-radius: 8px;
}

.my-panel textarea {
  resize: vertical;
  line-height: 1.7;
}

.save-profile-btn {
  margin-top: 24px;
}

.hint {
  color: #6b7280;
  font-size: 12px;
  line-height: 1.7;
}

/* ========================
   我的：发布列表
======================== */

.my-post {
  padding: 22px;
  margin-top: 20px;
  border: 1px solid #e5e7eb;
  border-radius: 12px;
}

.my-post-header,
.my-post-footer {
  display: flex;
  justify-content: space-between;
  align-items: center;
  gap: 16px;
}

.my-post-header h3 {
  margin: 0;
  overflow-wrap: anywhere;
}

.my-post-footer {
  margin-top: 20px;
  padding-top: 16px;
  border-top: 1px solid #f3f4f6;
}

.my-post-footer small {
  color: #6b7280;
}

.post-details {
  padding: 16px 0;
}

.post-details strong {
  display: block;
  margin-top: 14px;
}

.contact-status {
  color: #6b7280;
  font-size: 13px;
}

.status {
  flex-shrink: 0;
  padding: 6px 12px;
  border-radius: 20px;
  background: #fef3c7;
  color: #92400e;
  font-size: 13px;
}

.status.approved {
  background: #dcfce7;
  color: #166534;
}

.status.rejected {
  background: #fee2e2;
  color: #991b1b;
}

.delete-btn {
  padding: 9px 18px;
  border: 1px solid #ef4444;
  border-radius: 8px;
  background: white;
  color: #dc2626;
  white-space: nowrap;
}

.delete-btn:hover {
  background: #fef2f2;
}

/* ========================
   提示消息
======================== */

.toast {
  position: fixed;
  bottom: 25px;
  right: 25px;
  z-index: 100;
  max-width: min(420px, calc(100vw - 40px));
  padding: 16px 44px 16px 20px;
  border-radius: 10px;
  background: #eff6ff;
  color: #1d4ed8;
  box-shadow: 0 4px 18px #00000018;
  overflow-wrap: anywhere;
}

.toast.error {
  background: #fee2e2;
  color: #991b1b;
}

.toast-close {
  position: absolute;
  right: 12px;
  top: 10px;
  border: none;
  background: transparent;
  color: inherit;
  font-size: 22px;
}

.placeholder {
  padding: 100px 20px;
  text-align: center;
}

/* ========================
   窄屏适配
======================== */

@media (max-width: 850px) {
  .workspace,
  .inner-layout {
    grid-template-columns: 1fr;
  }

  .sidebar,
  .competition-sidebar {
    border-right: none;
    border-bottom: 1px solid #e5e7eb;
  }

  .sidebar button,
  .competition-sidebar > button {
    display: inline-block;
    width: auto;
  }

  .entry-grid {
    grid-template-columns: 1fr;
    margin-top: 30px;
  }

  .home {
    margin-top: 30px;
  }

  .content,
  .my-page {
    padding: 16px;
  }

  .panel,
  .my-panel {
    padding: 20px;
  }
}

@media (max-width: 600px) {
  .header {
    padding: 0 16px;
  }

  .site-description {
    display: none;
  }

  .tabs button {
    padding: 12px 8px;
  }

  .my-post-header,
  .my-post-footer {
    align-items: flex-start;
    flex-direction: column;
  }
}
</style>
